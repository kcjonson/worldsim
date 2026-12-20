#pragma once

// ConstructionSystem - drives the structure build lifecycle as a goal source.
//
// Watches every entity carrying Structure + StructureBlueprint and walks it
// through the construction loop (building-construction-architecture.md D7).
// Foundations, walls, and openings share the lifecycle machinery; they differ only
// at the front of the pipeline:
//   Foundations start at Clearing and keep their footprint clear until building starts.
//   Walls have no clear phase (they sit on a cleared, built foundation), so they
//     start at AwaitingMaterials. Their haul + build goals are GATED: a wall's
//     umbrella stays Blocked, and no material/build goals emit, until the host
//     foundation is Built (design: walls draw on a foundation blueprint but only
//     build once the foundation finishes). isWallHostBuilt owns that gate.
//   Openings (doors/windows) also have no clear phase (they sit on a wall, blueprint or
//     built, on a cleared foundation), so they start at AwaitingMaterials too. Same gate shape as
//     walls but one level up: an opening's umbrella stays Blocked, and no material/
//     build goals emit, until its host wall SEGMENT is Built. isOpeningHostSegmentBuilt
//     owns that gate.
//
//   Clearing           -> the foundation is a region that clears its ground through marks
//                         (MarkRegistry): each pass its footprint is scanned and every
//                         harvestable on it, or reaching over its edge, carries the
//                         region's mark (Chop, Harvest, Mine, by the thing's order), whose
//                         goal is a child of the umbrella. Advance to AwaitingMaterials once
//                         the footprint is clear (no harvestable on it, every chunk under it
//                         placed). (Foundations only.)
//   AwaitingMaterials  -> accept and emit a Harvest per outstanding material (Wood
//                         from trees, carried to the site where the deposit records it
//                         directly onto the blueprint's delivered[] manifest); advance
//                         to UnderConstruction once materialsComplete(). The footprint is
//                         still scanned every pass: what turns up is marked at once, and
//                         the material goals are held (Blocked, nothing accepted) until
//                         its marks are done.
//                         A foundation is built on bare ground: entering UnderConstruction,
//                         its marks go and what still lies or grows on its footprint leaves
//                         it (bareSites). From then on its floor keeps the ground clear.
//   UnderConstruction  -> emit one Build goal; ActionSystem's Build action
//                         advances workDone. Multiple colonists may build the
//                         same blueprint concurrently.
//   Complete           -> stop emitting; the ConstructionWorld state flip and
//                         toast happen via ActionSystem's structure-completed
//                         callback (wired in GameScene).
//
// Goals are emitted through GoalTaskRegistry with owner ConstructionGoalSystem
// so AIDecisionSystem scores and picks them up like any other goal.
//
// Goal-graph shape (mirrors CraftingGoalSystem): ONE top-level umbrella goal per
// blueprint, keyed by destinationEntity, persists across every phase. The umbrella
// is the Build goal and the root material deliveries count toward. Every phase goal
// (a site mark's, a Harvest per material) is a CHILD of it (parentGoalId = umbrella id), which exempts the
// children from the registry's single-top-level-goal-per-destination guard so a
// multi-material site can carry several Harvest goals at once. The umbrella
// is Blocked while clearing or awaiting materials and flips Available only at
// UnderConstruction, exactly like a Craft goal. Goals are cleaned up via
// removeGoalWithChildren when a blueprint entity disappears or completes.
//
// This system lives in libs/sim and links ConstructionWorld directly (it is
// part of the sim lib). It does NOT flip ConstructionWorld state itself; that
// is the app's job via the ActionSystem completion callback, keeping the
// cross-layer signal on the same callback pattern ActionSystem already uses.
//
// Priority 58: after BuildGoalSystem (57), before AIDecisionSystem (60), so a
// freshly emitted goal is visible the same frame the AI evaluates.

#include "../DropResourceCallback.h"
#include "../EntityID.h"
#include "../ISystem.h"
#include "../SetDownSpotCallback.h"
#include "../components/StructureBlueprint.h"

#include <assets/placement/SpatialIndex.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace world {
	struct ChunkCoordinate;
}

namespace assets {
	class PlacementExecutor;
	class AssetRegistry;
} // namespace assets

namespace construction {
	class ConstructionWorld;
	class BuiltSeamClosures;
	struct WallStand;
} // namespace construction

namespace ecs {

	class World;
	struct Structure;				 // defined in components/Structure.h
	enum class GoalStatus : uint8_t; // defined in GoalTaskRegistry.h
	struct FootprintBounds;			 // defined in GoalTaskRegistry.h

	/// Pure phase-decision result, independent of ECS/placement wiring so it can be
	/// unit-tested directly. Tells the system what the blueprint's phase SHOULD be and
	/// which goal kinds to emit this tick.
	struct ConstructionDecision {
		StructureBlueprint::BuildPhase nextPhase = StructureBlueprint::BuildPhase::Clearing;
		bool						   materialsHeld = false;	  // footprint not yet clear: its marks are worked, materials wait
		bool						   emitMaterialGoals = false; // clear, materials outstanding: accept materials, emit their Harvests
		bool						   emitBuildGoal = false;	  // materials staged: emit a Build goal
	};

	/// Decide forward build progression only, from the two facts the system measures each
	/// tick: whether the footprint is clear of harvestables, and whether the material
	/// manifest is satisfied. A site waiting for materials that is not clear keeps waiting with
	/// its materials held, rather than going back to Clearing. Pure; no side effects.
	///
	/// Does NOT handle demolishing. Callers MUST route a demolishing blueprint to the
	/// deconstruct path (decideDeconstruct) before reaching this helper; passing one here
	/// would mis-decide it as a build.
	[[nodiscard]] ConstructionDecision
	decideConstructionPhase(const StructureBlueprint& blueprint, bool footprintClear, bool materialsComplete);

	/// ConstructionSystem - foundation lifecycle goal source (see file header).
	class ConstructionSystem : public ISystem {
	  public:
		ConstructionSystem() = default;

		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 58; }
		[[nodiscard]] const char* name() const override { return "Construction"; }

		/// Inject the app-owned topology store (foundation footprints) and the placement
		/// data used to detect footprint blockers. Called once from GameScene after both
		/// the ConstructionWorld and PlacementExecutor exist.
		void setConstructionWorld(construction::ConstructionWorld* constructionWorld) { m_constructionWorld = constructionWorld; }
		void setPlacementData(assets::PlacementExecutor* placementExecutor, const std::unordered_set<world::ChunkCoordinate>* processedChunks) {
			m_placementExecutor = placementExecutor;
			m_processedChunks = processedChunks;
		}

		/// Debug: count of blueprints the system is actively driving this tick.
		[[nodiscard]] size_t getActiveBlueprintCount() const { return m_activeBlueprintCount; }

		/// DEV/TEST ONLY. When on, every committed blueprint is driven straight to Built
		/// each tick (materials credited, work completed, phase flipped) without any
		/// colonist clear/haul/build. Inert when off: normal play is untouched and
		/// determinism is unaffected. Toggled from the debug HTTP API (/api/dev/freebuild).
		void			   setFreeBuild(bool on) { m_freeBuild = on; }
		[[nodiscard]] bool freeBuild() const { return m_freeBuild; }

		/// DEV/TEST ONLY. Drive a single blueprint entity straight to Built right now,
		/// independent of the free-build flag: set delivered[] = required to satisfy the
		/// manifest, set workDone = workTotal, flip phase to Complete, and
		/// fire the structure-completed callback so the ConstructionWorld state flip and
		/// render update happen through the SAME path a normal build takes. Returns false
		/// if the entity is not a non-Complete foundation/wall blueprint. Used by the
		/// programmatic-foundation dev endpoint (built=1).
		bool forceCompleteBlueprint(EntityID blueprintEntity);

		/// Set the callback fired when free-build completes a structure. Wired to the
		/// SAME lambda GameScene gives ActionSystem's structure-completed callback, so a
		/// free-built structure is indistinguishable from a normally-built one.
		using StructureCompletedCallback = std::function<void(EntityID)>;
		void setStructureCompletedCallback(StructureCompletedCallback callback) { m_onStructureCompleted = std::move(callback); }

		/// Set the callback fired when a demolishing blueprint has no work to undo (workDone <= 0)
		/// and is therefore removed immediately. Wired to the SAME lambda GameScene gives
		/// ActionSystem's structure-deconstructed callback, so a no-work removal takes the same
		/// topology-removal path a worked deconstruct does.
		using StructureDeconstructedCallback = std::function<void(EntityID)>;
		void setStructureDeconstructedCallback(StructureDeconstructedCallback callback) {
			m_onStructureDeconstructed = std::move(callback);
		}

		/// Set the callback that spawns a loose, haulable resource pile (defName, x, y, qty) on the
		/// ground. Fired when a cancelled/demolished blueprint dumps its staged delivered[] materials
		/// so they are not lost. Wired to the SAME shared drop helper GameScene gives ActionSystem's
		/// drop-resource callback, so there is one ground-pile spawn path.
		void setDropResourceCallback(DropResourceCallback callback) { m_onDropResource = std::move(callback); }

		/// Set the callback that answers where a packaged item set down off a site goes. Wired to the same
		/// rule GameScene gives AIDecisionSystem for a colonist setting one down.
		void setPackagedSetDownCallback(SetDownSpotCallback callback) { m_packagedSetDown = std::move(callback); }

		/// Drop every construction goal a blueprint owns (the umbrella and its phase
		/// children). The next tick rebuilds the tree from the blueprint's current
		/// footprint, manifest, and position; used when a foundation is reshaped in place.
		void resetBlueprintGoals(EntityID blueprintEntity);

		/// Follow a foundation blueprint reshaped in place: its goal tree keeps its identity, so the claims
		/// and deliveries in flight on it stay good, and takes the site's new position; the new outline is
		/// scanned at once, so marks outside it go and what the added ground holds is marked, and an
		/// umbrella holding builder spots takes spots for the new ring. Claims hold
		/// spots by index, so a builder keeps his index and works from where it now lies, and one whose index
		/// the smaller ring no longer has picks afresh at his next decision.
		void followReshapedFoundation(EntityID blueprintEntity);

		/// Cancel blueprint `blueprintEntity` now, in the caller's frame, the way a cancel order with no work
		/// to undo is carried out on a tick (removeCancelled): marked demolishing, everything delivered to it
		/// dropped at its site, its goals dropped, and the deconstructed callback taking it out of the
		/// topology, a wall's openings with it. Work done on it is lost, as for any cancelled blueprint. A
		/// blueprint foundation's cut cancels the walls it takes through here, so none outlives its ground.
		void cancelBlueprint(EntityID blueprintEntity);

		/// Withdraw the demolition order on `blueprintEntity` while no teardown work has gone into it: it is
		/// left as it was before the order, with no order, no work undone, and nothing refunded, and its
		/// Deconstruct goal goes, so a colonist on his way to it decides again (the deconstruct work's guards
		/// refuse a structure not ordered down). False, with nothing changed, when it is not ordered down or
		/// its teardown has started; started work finishes. A removal's cancel is its one caller.
		bool withdrawDemolition(EntityID blueprintEntity);

		/// Drop what `blueprintEntity` holds beyond its requirement at `at`, through the drop a cancelled
		/// blueprint's deliveries take, and keep the rest. A blueprint foundation cut smaller drops its excess so.
		void dropDeliveredBeyondRequired(EntityID blueprintEntity, world::WorldPoint at);

		/// DEV/TEST ONLY. Credit `amount` of `defName` onto the delivered[] manifests of all
		/// active (non-Complete) build sites, capped at each site's outstanding need so no
		/// site is over-filled, and stops once `amount` is exhausted. Returns the total
		/// credited across sites. Reuses StructureBlueprint::recordDelivery(), so it never
		/// duplicates the manifest math. Used by /api/dev/give?where=site.
		uint32_t creditMaterialToSites(const std::string& defName, uint32_t amount);

	  private:
		/// The foundation's footprint, its ring: what the clear gate, the site's marks, and baring the ground
		/// all measure against (FootprintBounds::overlappedBy).
		[[nodiscard]] FootprintBounds footprintBounds(uint64_t foundationId) const;

		/// A runtime-spawned harvestable (an ECS entity, not in the placement index): a colonist
		/// remembers it like placed flora, so it blocks a site and is marked the same way.
		/// `placed` is it as the nav mesh reads it (position, turn, scale, age class).
		struct SpawnedHarvestable {
			uint32_t			 defNameId = 0;
			world::WorldPoint	 point; // where it stands: `placed` is held as point.chunk()'s index would hold it
			assets::PlacedEntity placed;
		};

		/// Collect every spawned harvestable into m_spawnedHarvestables when a site is to be scanned, so each site's
		/// scan reads those few rather than every entity. The list is kept until it could have changed.
		void gatherSpawnedHarvestables();

		/// A harvestable a footprint scan found on the site, by kind and place.
		struct OnSite {
			uint32_t		  defNameId = 0;
			world::WorldPoint position;
		};
		/// What stands on a footprint: every harvestable on it (FootprintBounds::overlappedBy), placed flora and spawned
		/// harvestables (m_spawnedHarvestables) alike, those outside the ring with a body over it included, and whether a
		/// chunk under it has no flora placed yet. The site's marks are exactly `things`, the set its gate waits on.
		struct SiteScan {
			std::vector<OnSite> things;
			bool				unplacedChunk = false;
			/// Known clear: nothing on it, and every chunk under it placed.
			[[nodiscard]] bool clear() const { return things.empty() && !unplacedChunk; }
		};
		[[nodiscard]] SiteScan scanSite(const FootprintBounds& bounds) const;

		/// Match the marks of the site `blueprintEntity` to `onSite`, what a scan found on its footprint, each a child of
		/// its umbrella. Nothing with no mark system.
		void markSite(EntityID blueprintEntity, const FootprintBounds& footprint, uint64_t umbrellaGoalId, std::span<const OnSite> onSite);
		/// Let go every mark the site `blueprintEntity` holds.
		void dropSiteMarks(EntityID blueprintEntity);

		/// True once the wall segment's host foundation is Built. Walls draw on a
		/// foundation blueprint but only BUILD after the foundation finishes (design:
		/// Walls / Prerequisites), so this gates a wall blueprint's haul + build goals.
		/// True (ungated) when there is no ConstructionWorld wired (headless contexts).
		[[nodiscard]] bool isWallHostBuilt(uint64_t segmentId) const;

		/// True once the opening's host wall segment is Built. An opening sits on a wall,
		/// blueprint or built, and is built only once the wall is Built, so this gates an
		/// opening blueprint's haul + build goals exactly as isWallHostBuilt gates a wall's
		/// (one level up the topology: opening -> segment).
		/// True (ungated) when there is no ConstructionWorld wired (headless contexts);
		/// an unknown opening or unknown host segment stays gated (false).
		[[nodiscard]] bool isOpeningHostSegmentBuilt(uint64_t openingId) const;

		/// Create (or fetch) the per-blueprint umbrella goal: a single top-level Build goal
		/// keyed by destinationEntity that every phase goal hangs under as a child. It is
		/// Blocked until materials are staged, then Available at UnderConstruction (like a
		/// Craft goal). Returns the stable umbrella goal id so phase goals can parent to it.
		/// A foundation's umbrella takes its builder spots as it turns Available and drops them
		/// when it stops being Available.
		uint64_t ensureUmbrellaGoal(EntityID blueprintEntity, const Structure& structure, const StructureBlueprint& blueprint, GoalStatus status);

		/// The builder spots of a foundation's footprint (construction/BuilderSpots.h) under the
		/// constraints.xml caps; empty for a wall or an opening, or with no topology wired.
		[[nodiscard]] std::vector<world::WorldPoint> foundationBuilderSpots(const Structure& structure) const;

		/// The sides of a wall its builders may stand on (construction::wallStands); empty for a foundation
		/// or an opening, or with no topology wired. A wall's umbrella takes them as it turns Available and
		/// drops them when it stops being Available, like a foundation's spots.
		[[nodiscard]] std::vector<construction::WallStand> wallStandsFor(const Structure& structure) const;
		[[nodiscard]] std::vector<construction::WallStand>
		wallStandsFor(const Structure& structure, const construction::BuiltSeamClosures& builtClosures) const;

		/// Work out every Available wall umbrella's sides again when what they depend on has changed (a
		/// segment or an opening built, added, or removed), checked every frame rather than every
		/// kUpdateFrameInterval: a wall completing beside one being built can close its loop.
		void refreshWallStands();
		/// The segments and openings by id and built state, hashed: what a wall's sides depend on.
		[[nodiscard]] std::uint64_t wallSidesInputs() const;

		/// How far into the footprint a builder spot sits from the ring: a colonist's half-width
		/// (pathingClearanceMeters 0.7 / 2) plus a margin, so a builder at a spot in the middle of an
		/// edge stands clear of it. Near a sharp corner a spot can still sit close to the other edge,
		/// and on a footprint too narrow for it the inset is dropped and the spot stays on the ring.
		static constexpr float kBuilderSpotInsetMeters = 0.5F;

		/// Drive a demolishing blueprint's Deconstruct goal. Mirrors ensureUmbrellaGoal but the
		/// goal is a top-level Deconstruct keyed by destinationEntity (no children). It is
		/// Available only once the structure's dependents are gone (cascade gate), else Blocked,
		/// so a fully-marked building tears down in order: openings -> walls -> foundation. Any
		/// Build umbrella+children for the entity are dropped first (it's being torn down, not
		/// built). Returns void; it drives the Deconstruct goal as a side effect.
		///
		/// Edge case: a blueprint with workDone <= 0 has no work to undo (the `<work>` guards would
		/// refuse it), so there is nothing for a colonist to deconstruct. Such a structure is
		/// removed immediately via the deconstructed-completion callback (the SAME removal path a
		/// worked deconstruct fires on completion), instead of emitting an un-actionable goal. Its
		/// staged materials are dumped here at order-time (100%, delivered[] cleared) rather than at
		/// the callback, since the site vanishes at once.
		///
		/// A floor removal with no work to undo still waits on its gate, then fires the deconstructed callback (which
		/// salvages its share) rather than being dumped as a cancelled site.
		///
		/// A structure whose topology record is already gone (cancelled outside a tick by
		/// cancelBlueprint or a removal's cancel, its entity waiting for the deferred destroy) keeps no goal.
		void decideDeconstruct(EntityID blueprintEntity, const Structure& structure, StructureBlueprint& blueprint);

		/// Remove a demolishing blueprint at once: a wall's openings cancelled with their deliveries returned,
		/// its own deliveries dumped, its goals dropped, and the deconstructed callback fired. The no-work
		/// branch of decideDeconstruct, and cancelBlueprint.
		void removeCancelled(EntityID blueprintEntity, const Structure& structure, StructureBlueprint& blueprint);

		/// Whether the structure still has its topology record. One the deconstructed callback has taken
		/// out waits for its entity's deferred destroy, and is not removed again. True with no topology wired.
		[[nodiscard]] bool hasTopologyRecord(const Structure& structure) const;

		/// Drop each material `blueprint` holds beyond what it keeps (its requirement when
		/// `keepRequired`, else nothing) at `at`, and keep the rest on its manifest.
		void dropDelivered(StructureBlueprint& blueprint, world::WorldPoint at, bool keepRequired);

		/// Dump ALL of a demolished blueprint's staged delivered[] materials to the ground as loose,
		/// haulable piles at its position (via the drop-resource callback, which splits each quantity
		/// into stacks and scatters them), then clear delivered[]. A cancel (removeCancelled: the
		/// no-work branch of decideDeconstruct, and cancelBlueprint) calls it for the blueprint itself
		/// and, through cancelOpeningsOnWall, for each opening on a cancelled wall: the site is removed
		/// promptly and its in-flight materials go loose at once. A worked/built teardown does NOT call this; its salvage drop
		/// happens at deconstruct-COMPLETION (the structure is removed) via GameScene's deconstructed
		/// callback, which reads the still-intact delivered[] and returns only the refundPercent% cut.
		/// No-op when delivered[] is empty or no drop callback is wired (headless); delivered[] is
		/// cleared regardless so the manifest never re-dumps.
		void dumpDeliveredToGround(EntityID blueprintEntity, StructureBlueprint& blueprint);

		/// A wall's demolition takes the openings on it down too: each opening's blueprint is marked
		/// demolishing (so the cascade gate on the wall opens), and when `returnMaterials` (the wall
		/// is a no-work cancel, removed this tick along with its openings) the materials delivered
		/// to an opening return to the ground and its goals are dropped.
		void cancelOpeningsOnWall(uint64_t segmentId, bool returnMaterials);

		/// Cascade gate: true once a demolishing structure's dependents are gone, so its
		/// Deconstruct goal may go Available. A foundation waits until no wall is hosted on it and
		/// no extension waits to merge into it; a wall waits until no opening sits on it; a floor
		/// removal waits until no wall on its foundation reaches over the part
		/// (construction::wallsOutsideOutline); an opening has no dependents (always cleared).
		/// True (ungated) when there is no ConstructionWorld wired (headless contexts).
		[[nodiscard]] bool deconstructDependentsCleared(const Structure& structure) const;

		/// While materials are due, the umbrella accepts each material the site still lacks (any
		/// colonist carrying it may deliver it), and one Harvest CHILD per such material marks that
		/// cutting it is open. Each cut carries its yield to the blueprint, where the deposit records it
		/// onto delivered[]. A held Harvest child opens again.
		void emitMaterialGoals(EntityID blueprintEntity, const StructureBlueprint& blueprint, uint64_t umbrellaGoalId);

		/// Retire the material Harvest children once materials are staged. The umbrella itself is left in place.
		void retireMaterialGoals(EntityID blueprintEntity, uint64_t umbrellaGoalId);
		/// Hold the material Harvest children (Blocked) while the site's marks are outstanding; the umbrella
		/// accepts nothing meanwhile (ensureUmbrellaGoal clears what it accepts each pass).
		void holdMaterialGoals(uint64_t umbrellaGoalId);
		/// Shared by the free-build flag path and forceCompleteBlueprint: stage materials,
		/// finish work, flip phase, fire the completion callback. `blueprint` and `structure`
		/// belong to `entity`. The caller has already confirmed the blueprint is a non-Complete
		/// foundation/wall.
		void completeBlueprintNow(EntityID entity, StructureBlueprint& blueprint);

		construction::ConstructionWorld*				  m_constructionWorld = nullptr;
		assets::PlacementExecutor*						  m_placementExecutor = nullptr;
		const std::unordered_set<world::ChunkCoordinate>* m_processedChunks = nullptr;

		// DEV/TEST: instant-build flag and the completion callback it (and
		// forceCompleteBlueprint) fire. Off / null in normal play.
		bool					   m_freeBuild = false;
		StructureCompletedCallback m_onStructureCompleted = nullptr;

		// Fired when a demolishing blueprint with no work to undo is removed immediately.
		StructureDeconstructedCallback m_onStructureDeconstructed = nullptr;

		// Spawns loose ground piles for a cancelled blueprint's staged materials. Null in headless
		// contexts (the dump is then skipped; the manifest is cleared regardless).
		DropResourceCallback m_onDropResource = nullptr;

		// Where a packaged item moved off a site is set down. Null in headless contexts (it then stays).
		SetDownSpotCallback m_packagedSetDown = nullptr;

		// Entities already warned about a missing deconstructed callback. Without the callback the
		// blueprint can't be removed, so it re-enters the no-work branch every tick; this throttles
		// the warning to once per entity (headless/test contexts where no callback is wired).
		std::unordered_set<EntityID> m_warnedNoDeconstructCallback;

		size_t m_activeBlueprintCount = 0;

		// The topology version and wallSidesInputs() the wall umbrellas' sides were last worked out at.
		std::uint64_t wallSidesVersion = 0;
		std::uint64_t wallSidesHash = 0;

		// The spawned harvestables, gathered again only when an entity with an Appearance was added or any was destroyed.
		std::vector<SpawnedHarvestable> m_spawnedHarvestables;
		std::size_t						m_appearanceCount = 0;
		bool							m_spawnedStale = true;
		const World*					m_watchedWorld = nullptr;
		bool							m_warnedNoMarks = false;

		/// Footprints of foundations that entered construction this pass, bared by bareSites
		std::vector<FootprintBounds> m_sitesEnteringConstruction;
		static constexpr float		 kPileMoveMargin = 0.5F;

		/// Parts of floors whose removal work opened this pass, cleared by clearRemovedParts
		std::vector<FootprintBounds> partsOpeningForRemoval;

		/// Bare the ground of each site entering construction, so nothing is built over. Harvestables
		/// are gone by then (their marks hold the site until they are). Something to carry, a loose pile or a
		/// placed stone, is dropped again just outside; with no drop path wired it stays where it is.
		/// A packaged item lying there is set down just outside the same way. Every other placed static
		/// (groundcover, a rock) is removed.
		void bareSites();
		/// Set the piles and packaged items lying on each part of a floor whose removal work opened this
		/// pass down just outside it, as bareSites does for a site (a built floor holds no other static).
		void clearRemovedParts();
		/// Queue removal order `structure`'s part for clearRemovedParts, as its floor work opens. Nothing with no topology wired.
		void queuePartForClearing(const Structure& structure);
		void removeStaticsFromSites();
		void movePilesOffSites(const std::vector<FootprintBounds>& sites);
		void movePackagedOffSites(const std::vector<FootprintBounds>& sites);

		// Throttle like the other goal systems: lifecycle changes are slow relative to frames.
		int					 m_frameCounter = 0;
		static constexpr int kUpdateFrameInterval = 30; // ~0.5s at 60fps
	};

	/// The footprint of every foundation that is not built yet (a blueprint being cleared, awaiting
	/// materials, or under construction), in the world's foundation order, then every part of a floor a
	/// pending removal is taking off: the ground a drop keeps off and furniture is never set up on.
	[[nodiscard]] std::vector<FootprintBounds> constructionSiteFootprints(const construction::ConstructionWorld& world);

} // namespace ecs
