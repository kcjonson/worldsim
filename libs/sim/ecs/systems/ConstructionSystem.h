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
//                         placed). A loose pile, or a placed thing that can be carried, that
//                         the blueprint has no more use for is marked too (Carry off), and
//                         holds nothing but the start of building. (Foundations only.)
//   AwaitingMaterials  -> accept each outstanding material and have ColonySupply keep
//                         the goals that bring it: a Haul from loose piles and storage, a
//                         Harvest from what yields it. A deposit records it directly onto
//                         the blueprint's delivered[] manifest; advance to
//                         UnderConstruction once materialsComplete(). The footprint is
//                         still scanned every pass: what turns up is marked at once, and
//                         the material goals are held (Blocked, nothing accepted) until
//                         its marks are done.
//                         A foundation is built on bare ground: it enters UnderConstruction
//                         only once nothing is left to carry off, then its groundcover goes
//                         (bareSites). From then on its floor keeps the ground clear.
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
// (a site mark's, a material's Haul or Harvest) is a CHILD of it (parentGoalId = umbrella id), which exempts the
// children from the registry's single-top-level-goal-per-destination guard so a
// site can carry several supply goals at once. The umbrella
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
#include "../SpawnedThings.h"
#include "../components/StructureBlueprint.h"

#include <assets/placement/SpatialIndex.h>

#include <cstddef>
#include <cstdint>
#include <world/chunk/ChunkCoordinate.h>

#include <functional>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace world::globe {
	class GroundKeeper;
} // namespace world::globe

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

	class ColonySupply;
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
		bool						   emitMaterialGoals = false; // clear, materials outstanding: accept materials, open their supply
		bool						   emitBuildGoal = false;	  // materials staged: emit a Build goal
	};

	/// Decide forward build progression only, from the three facts the system measures each
	/// tick: whether the footprint is clear of harvestables, whether nothing is left on it to
	/// carry off, and whether the material manifest is satisfied. What is to be carried off
	/// holds the start of building alone, so materials go on arriving meanwhile. A site waiting for materials that is not clear keeps waiting with
	/// its materials held, rather than going back to Clearing. Pure; no side effects.
	///
	/// Does NOT handle demolishing. Callers MUST route a demolishing blueprint to the
	/// deconstruct path (decideDeconstruct) before reaching this helper; passing one here
	/// would mis-decide it as a build.
	[[nodiscard]] ConstructionDecision
	decideConstructionPhase(const StructureBlueprint& blueprint, bool footprintClear, bool footprintBare, bool materialsComplete);

	/// How far past a foundation site's ring its scan for blockers reads: the farthest any placed collider reaches, so a
	/// trunk standing outside with its foot on the site is found. A site holds its chunks out to it, so no chunk its scan
	/// reads unloads under it.
	[[nodiscard]] float siteScanReachMeters();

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
		void setPlacementData(assets::PlacementExecutor* placementExecutor, const world::globe::GroundKeeper* chunkGround) {
			m_placementExecutor = placementExecutor;
			ground = chunkGround;
		}

		/// DEV/TEST ONLY. When on, every committed blueprint is driven straight to Built
		/// each tick (materials credited, work completed, phase flipped) without any
		/// colonist clear/haul/build. Inert when off: normal play is untouched and
		/// determinism is unaffected. Toggled from the debug HTTP API (/api/dev/freebuild).
		void			   setFreeBuild(bool on) { m_freeBuild = on; }
		[[nodiscard]] bool freeBuild() const { return m_freeBuild; }

		/// Times ground was looked for to set a site's loose thing down on, since construction. Tests read it.
		[[nodiscard]] std::uint64_t setDownSearches() const { return setDownSearchCount; }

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

		/// Set the callback that answers where a packaged item moved off a site completed at once goes. Wired to the same
		/// rule GameScene gives AIDecisionSystem for a colonist setting one down.
		void setPackagedSetDownCallback(SetDownSpotCallback callback) { m_packagedSetDown = std::move(callback); }

		/// A structure was built: what waited on it (a foundation's walls, a wall's openings) is on offer at the next update,
		/// before anyone decides. The rest wait for the poll, which keeps its frame.
		void structureBuilt() { structureCompleted = true; }

		/// The last of `site`'s materials is in: at the next update, before anyone decides, its building is on offer, a
		/// foundation's ground bared for it. The rest wait for the poll, as above.
		void materialsDelivered(EntityID site) { suppliedSites.push_back(site); }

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
		/// Bring the goals of the site `entity` up to date; false when it is to have none.
		bool keepSiteGoals(EntityID entity, const Structure& structure, StructureBlueprint& blueprint, ColonySupply& supply);
		/// Whether the wall or opening waits for what it stands on to be built.
		[[nodiscard]] bool awaitsHost(const Structure& structure) const;
		/// keepSiteGoals for each site that waited on its host at the last pass and no longer does.
		void openHostedSites();
		/// keepSiteGoals for each site whose last material came in since the last update.
		void startSuppliedSites();

		/// The foundation's footprint, its ring and holes: what the clear gate, the site's marks, and baring the ground
		/// all measure against (FootprintBounds::overlappedBy).
		[[nodiscard]] FootprintBounds footprintBounds(uint64_t foundationId) const;

		/// A thing a footprint scan found on the site, by kind and place, and the crate it is, if one.
		struct OnSite {
			uint32_t		  defNameId = 0;
			world::WorldPoint position;
			EntityID		  crate = kInvalidEntity;
		};
		/// What stands on a footprint: every harvestable on it (FootprintBounds::overlappedBy), placed flora and spawned
		/// harvestables (m_spawned, SpawnedThings.h) alike, those outside the ring with a body over it included, and whether a
		/// chunk under it has no flora placed yet. `loose` is what lies on it to be carried off: a crate, or a pile or a
		/// placed thing that can be carried, that the blueprint asks for no more of. The site's marks are exactly the two lists, the sets
		/// its gates wait on.
		struct SiteScan {
			std::vector<OnSite> things;
			std::vector<OnSite> loose;
			bool				unplacedChunk = false;
			/// Known clear: nothing on it, and every chunk under it placed.
			[[nodiscard]] bool clear() const { return things.empty() && !unplacedChunk; }
		};
		[[nodiscard]] SiteScan scanSite(const FootprintBounds& bounds, const StructureBlueprint& blueprint) const;
		/// What lies on a part of a floor to be carried off before it is taken up: its loose piles and crates.
		[[nodiscard]] SiteScan scanPart(const FootprintBounds& part) const;
		/// The ground a loose thing lies on that is to be cleared, the blueprint there whose materials stay, if any, and the
		/// scan it goes in; no scan where there is none.
		struct ScannedGround {
			const FootprintBounds*	  bounds = nullptr;
			const StructureBlueprint* wanted = nullptr;
			SiteScan*				  scan = nullptr;
		};
		/// Every loose pile and crate once, each into the scan of the ground `groundAt` names for it and where it lies.
		template <typename GroundAt> void scanLoose(const GroundAt& groundAt) const;
		/// The loose piles to be carried off: each the marks can have carried and `wanted` asks for no more of.
		template <typename GroundAt> void scanPiles(const GroundAt& groundAt) const;
		/// The crates to be carried off: all but one to be installed there or where it lies. One in
		/// somebody's arms is still where he lifted it, until he sets it down or carries it to its placement: work begun
		/// before then would have him set it down off that ground, metres away.
		template <typename GroundAt> void scanCrates(const GroundAt& groundAt) const;
		/// Whether whoever carries `crate` is taking it somewhere for another goal than `goalId`.
		[[nodiscard]] bool carriedElsewhere(EntityID crate, uint64_t goalId) const;
		/// Whether a mark could have a thing of `defNameId` carried off; one nobody can lift never holds a site.
		[[nodiscard]] bool canBeCarriedOff(uint32_t defNameId) const;

		/// Match the marks of the site `blueprintEntity` to what `scan` found on its footprint, each a child of `rootGoalId`,
		/// its umbrella or its Deconstruct goal; a doorway has none.
		/// Where a loose thing goes is found as it is marked, and again when the structures change or while nowhere was.
		/// Nothing with no mark system.
		void markSite(EntityID blueprintEntity, const FootprintBounds& footprint, std::optional<uint64_t> rootGoalId, const SiteScan& scan);
		/// Have what lies in a built door's doorway carried off, as from a site (doors.md).
		void clearDoorways();
		/// The ground what is carried off is not set down on: the construction sites and the built doors' doorways.
		[[nodiscard]] std::vector<FootprintBounds> groundKeptClear() const;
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
		/// segment or an opening built, added, or removed, or a door locked or unlocked), checked every frame rather than every
		/// kUpdateFrameInterval: a wall completing beside one being built can close its loop.
		void refreshWallStands();
		/// The segments and openings by id and built state, and the doors locked, hashed: what a wall's sides depend on.
		[[nodiscard]] std::uint64_t wallSidesInputs() const;

		/// How far into the footprint a builder spot sits from the ring: a colonist's half-width
		/// (pathingClearanceMeters 0.7 / 2) plus a margin, so a builder at a spot in the middle of an
		/// edge stands clear of it. Near a sharp corner a spot can still sit close to the other edge,
		/// and on a footprint too narrow for it the inset is dropped and the spot stays on the ring.
		static constexpr float kBuilderSpotInsetMeters = 0.5F;

		/// Drive a demolishing blueprint's Deconstruct goal. Mirrors ensureUmbrellaGoal but the
		/// goal is a top-level Deconstruct keyed by destinationEntity. It is
		/// Available only once the structure's dependents are gone (cascade gate), else Blocked,
		/// so a fully-marked building tears down in order: openings -> walls -> foundation. A part of a floor also waits
		/// until what lies on it is carried off, by marks that are the goal's children; once open it is not looked over again. Any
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
		/// colonist carrying it may deliver it) and asks the colony's supply for them. Each delivery is
		/// recorded onto delivered[]. While the site's marks are outstanding the supply is held
		/// (holdSupplyGoals) and the umbrella accepts nothing (ensureUmbrellaGoal clears what it accepts each pass).
		void requestMaterials(const StructureBlueprint& blueprint, uint64_t umbrellaGoalId, ColonySupply& supply);

		/// Shared by the free-build flag path and forceCompleteBlueprint: stage materials,
		/// finish work, flip phase, fire the completion callback. `blueprint` and `structure`
		/// belong to `entity`. The caller has already confirmed the blueprint is a non-Complete
		/// foundation/wall.
		void completeBlueprintNow(EntityID entity, StructureBlueprint& blueprint);

		construction::ConstructionWorld*				  m_constructionWorld = nullptr;
		assets::PlacementExecutor*						  m_placementExecutor = nullptr;
		const world::globe::GroundKeeper* ground = nullptr;

		// DEV/TEST: instant-build flag and the completion callback it (and
		// forceCompleteBlueprint) fire. Off / null in normal play.
		bool					   m_freeBuild = false;
		StructureCompletedCallback m_onStructureCompleted = nullptr;

		// Fired when a demolishing blueprint with no work to undo is removed immediately.
		StructureDeconstructedCallback m_onStructureDeconstructed = nullptr;

		// Spawns loose ground piles for a cancelled blueprint's staged materials. Null in headless
		// contexts (the dump is then skipped; the manifest is cleared regardless).
		DropResourceCallback m_onDropResource = nullptr;

		// Where a packaged item moved off a site completed at once is set down. Null in headless contexts (it then stays).
		SetDownSpotCallback m_packagedSetDown = nullptr;

		// Entities already warned about a missing deconstructed callback. Without the callback the
		// blueprint can't be removed, so it re-enters the no-work branch every tick; this throttles
		// the warning to once per entity (headless/test contexts where no callback is wired).
		std::unordered_set<EntityID> m_warnedNoDeconstructCallback;

		// The topology and door setting versions and wallSidesInputs() the wall umbrellas' sides were last worked out at.
		std::uint64_t wallSidesVersion = 0;
		std::uint64_t wallSidesDoorSettingVersion = 0;
		std::uint64_t wallSidesHash = 0;

		/// The spawned harvestables a site's scan reads, kept until they could have changed.
		SpawnedHarvestables m_spawned;
		bool m_warnedNoMarks = false;

		/// Footprints of foundations that entered construction this pass, bared by bareSites, and those of them completed at
		/// once (completeBlueprintNow), whose loose things nobody carried off
		std::vector<FootprintBounds> m_sitesEnteringConstruction;
		std::vector<FootprintBounds> sitesCompletedAtOnce;
		std::vector<EntityID>		 doorwaysMarked; // the doors whose doorways hold marks
		static constexpr float		 kPileMoveMargin = 0.5F;
		/// The topology version and the closed doors' revision the marks' set-down spots were last found at, and the nav
		/// mesh's epoch, which counts for a thing with no spot alone.
		std::uint64_t setDownSpotsVersion = 0;
		std::uint64_t setDownSpotsClosedDoors = 0;
		std::uint64_t setDownSpotsMeshEpoch = 0;
		std::uint64_t setDownSearchCount = 0;
		[[nodiscard]] std::uint64_t navMeshEpoch() const;
		[[nodiscard]] std::uint64_t closedDoorsRevision() const;

		/// Bare the ground of each site entering construction, so nothing is built over. Harvestables and what can be
		/// carried are gone by then (their marks hold the site until they are), but for a site completed at once, where a
		/// loose pile or a placed stone is dropped again just outside; with no drop path wired it stays where it is.
		/// A packaged item lying there is set down just outside too. Every other placed static (groundcover, a rock) is removed.
		void bareSites();
		void removeStaticsFromSites();
		void movePilesOffSites(const std::vector<FootprintBounds>& sites);
		void movePackagedOffSites(const std::vector<FootprintBounds>& sites);
		/// Where what lies at `from` on `site` is moved to: the ground off it and every other site (groundOffSites), else just
		/// past its own nearest edge.
		[[nodiscard]] world::WorldPoint pastSites(const world::WorldPoint& from, const FootprintBounds& site) const;

		bool				  structureCompleted = false;
		std::vector<EntityID> sitesAwaitingHost;
		std::vector<EntityID> suppliedSites;

		// Throttle like the other goal systems: lifecycle changes are slow relative to frames.
		int					 m_frameCounter = 0;
		static constexpr int kUpdateFrameInterval = 30; // ~0.5s at 60fps
	};

	/// The footprint of every foundation that is not built yet (a blueprint being cleared, awaiting
	/// materials, or under construction), in the world's foundation order, then every part of a floor a
	/// pending removal is taking off: the ground a drop keeps off and furniture is never set up on.
	[[nodiscard]] std::vector<FootprintBounds> constructionSiteFootprints(const construction::ConstructionWorld& world);

	/// The doorway of every built door, which what is let go of keeps off where there is other ground.
	[[nodiscard]] std::vector<FootprintBounds> builtDoorways(const construction::ConstructionWorld& world);

	/// The footprints among those whose loose things are still used or carried off: a foundation clearing its ground or
	/// awaiting materials. Goods may lie there; under construction nobody would fetch them.
	[[nodiscard]] std::vector<FootprintBounds>
	sitesBeingCleared(const World& world, const construction::ConstructionWorld& constructionWorld);

	/// The parts of floors ordered away whose floor work has not opened: what a colonist lets go of there is still carried
	/// off. What comes off the walls over one keeps off it, or it would hold its floor.
	[[nodiscard]] std::vector<FootprintBounds>
	partsBeingCleared(const World& world, const construction::ConstructionWorld& constructionWorld);

	/// Those of `sites` that what is let go of at `at` keeps off: all but one `at` is on that is among `cleared`, where it
	/// lies to be carried off again.
	[[nodiscard]] std::vector<FootprintBounds>
	sitesToKeepOff(world::WorldPoint at, std::vector<FootprintBounds> sites, std::span<const FootprintBounds> cleared);

} // namespace ecs
