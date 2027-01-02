#pragma once

// GoalTaskRegistry - Central catalog of goal-level work
//
// Tasks exist at the GOAL level (storage wants items, crafting needs materials),
// not at the ITEM level. This makes task counts bounded by O(goals) ~200 instead
// of O(discovered entities) ~100,000.
//
// Design: docs/design/game-systems/colonists/task-registry.md
// Architecture: docs/technical/task-generation-architecture.md

#include "ClaimIndex.h"
#include "EntityID.h"
#include "PlaceKey.h"
#include "StorageLevels.h"
#include "TargetIdentity.h"
#include "spatial/PointIndex.h"

#include <assets/AssetDefinition.h>
#include <assets/Entries.h>
#include <construction/WallStand.h>
#include <polygon/Region.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace assets {
	class AssetRegistry;
	struct PlacedEntity;
} // namespace assets

namespace ecs {

	class World;

	/// What a storage root's need is measured against: the stock colonists may haul in (the item's
	/// configured max, or physical room when none is set), or what cutting stocks it toward (the item's
	/// minimum or its category's). Craft and construction roots have one target and ignore it.
	enum class NeedBasis : uint8_t { Stock, Harvest };

	/// What a root goal needs of one item, before anything on its way is counted.
	struct RootNeed {
		uint32_t					units = 0; ///< of a craft or a build
		std::optional<StorageLevel> storage;   ///< of a storage root that may be stocked, which weighs what is arriving itself

		/// What it still needs once `arriving` is there.
		[[nodiscard]] uint32_t left(NeedBasis basis, Moving arriving = {}) const {
			if (!storage.has_value()) {
				return units > arriving.ofItem ? units - arriving.ofItem : 0U;
			}
			return basis == NeedBasis::Stock ? storage->room(arriving) : std::min(storage->shortage(arriving), storage->room(arriving));
		}
	};

	/// What colony work a goal stands for, separate from the task a colonist runs to serve it. A Harvest cuts toward the
	/// one item it names, and a Marked works the one thing a mark is on (MarkRegistry), a site's clearing included. A Field
	/// is the root of a field's own work, and is never worked itself. A Seed gathers the seed of a field's crop, and a
	/// Sow puts it in the ground that was tilled. Reap cuts what has ripened there.
	enum class GoalType : uint8_t { Haul, Harvest, Craft, Build, Deconstruct, PlacePackaged, Marked, Field, Till, Seed, Sow, Reap };

	/// Goal status for task hierarchy and dependency tracking
	enum class GoalStatus : uint8_t {
		Available,		 // Can be worked on now
		Blocked,		 // Craft waiting for all materials to be delivered
		NoSource,		 // Need known, but no source (stock or harvestable) is known yet
		NowhereToStand	 // Its destination is an item with no room in any use area: nothing is offered for it
	};

	/// Systems that can own/create goals
	/// Used to track which system is responsible for a goal's lifecycle
	enum class GoalOwner : uint8_t {
		StorageGoalSystem,	// Haul goals for storage containers
		CraftingGoalSystem, // Craft + child Harvest/Haul goals
		BuildGoalSystem,	// PlacePackaged goals
		ConstructionGoalSystem, // Foundation lifecycle: deliver Harvest/Haul, Build goals; a field's root and its Seed goal
		MarkRegistry,			// One Marked goal per mark
		StripSystem,			// A field's Till, Sow, and Reap goals
	};

	/// A blueprint's footprint: the foundation's ring (CCW) and holes (CW), held as world points and read in the frame at
	/// the ring's first vertex, with its bounding box in that frame's millimetres. contains() is the one definition of
	/// "inside the footprint" for a point: the box, inclusive, then the ring less its holes, their outlines counted
	/// inside. overlappedBy() is the one definition of a placed thing being on it.
	struct FootprintBounds {
		explicit FootprintBounds(const world::PointRing& footprintRing, std::span<const world::PointRing> footprintHoles = {});

		world::PointRing			  ring;
		std::vector<world::PointRing> holes;
		world::Frame				  frame;	   // at the ring's first corner
		geometry::RegionPolygon		  millimeters; // ring and holes in frame's millimetres
		geometry::Vec2i64			  lowest;	   // the box's corners in frame's millimetres
		geometry::Vec2i64			  highest;

		[[nodiscard]] bool contains(const world::WorldPoint& position) const;
		/// The same ground, corner for corner.
		[[nodiscard]] bool sameOutline(const FootprintBounds& other) const { return ring == other.ring && holes == other.holes; }
		/// A point strictly inside the footprint (an L's box centre can lie in its notch, a ring's in its hole).
		[[nodiscard]] world::WorldPoint interiorPoint() const;
		/// `position` itself when it lies outside and at least `margin` from every ring; else the point `margin` past
		/// the nearest edge, the outline's or a hole's, along the boundary's outward direction at the spot on it nearest
		/// `position`: the edge's normal, or at a vertex the bisector of the two edges meeting there. When that point lands
		/// back inside (a notch or a hole narrower than the margin), the next nearest edge is tried; when every one does,
		/// the nearest edge's point is given and the drop's own search for ground takes it from there.
		[[nodiscard]] world::WorldPoint nearestOutside(const world::WorldPoint& position, float margin) const;
		/// From `position`, inside or out, to the nearest of the outline and the holes'. Infinite out of the frame's reach.
		[[nodiscard]] float metersToEdge(const world::WorldPoint& position) const;

		/// The placed thing `placed`, standing at `at`, is on the footprint: its position is inside, or one of its
		/// colliders, as the nav mesh cuts it (nav::placedObstacleOutline, pad included), meets it
		/// (construction::ringMeetsRegion), so one in a hole is not. A thing with no collider is on it only when its
		/// position is.
		[[nodiscard]] bool
		overlappedBy(const assets::AssetRegistry& registry, world::WorldPoint at, const assets::PlacedEntity& placed) const;
	};

	/// What a mark clears its thing for.
	enum class MarkedFor : uint8_t { Player, BuildSite, FloorRemoval, Doorway, Field, Placement };

	/// The thing a Marked goal works: its place key, as Memory and the placement index name it, or a creature's animal key,
	/// and its mark's kind.
	struct MarkedThing {
		MarkTarget							   key;
		assets::EntryHandle<assets::MarkEntry> kind;
		/// The entity whose region owns the mark, while one does (MarkRegion::owner). The cut removes the thing whatever it
		/// gives, ripe or regrowing, and what can't be carried off drops where it stood.
		std::optional<EntityID> region;
		/// The registry sets it from the region and the parent as the goal is filed (noteRoot).
		MarkedFor purpose = MarkedFor::Player;
	};

	/// Whether `position` lies inside any of `sites` (FootprintBounds::contains).
	[[nodiscard]] bool anyFootprintContains(std::span<const FootprintBounds> sites, const world::WorldPoint& position);

	/// A goal-level task (e.g., "Storage wants rocks", "Crafting needs wood")
	///
	/// Key difference from old item-level tasks:
	/// - Old: One task per discovered loose item (O(discovered items) ~100,000)
	/// - New: One task per GOAL - storage, crafting station, etc. (O(goals) ~200)
	///
	struct GoalTask {
		// Identity
		uint64_t id = 0;	// Unique goal ID
		GoalType type{};

		// Destination (where items go / work happens)
		EntityID		  destinationEntity = kInvalidEntity; // Storage, crafting station, build site; for a mark's goal, the crate it is on, if any
		world::WorldPoint destinationPosition;
		uint32_t		  destinationDefNameId = 0; // For display

		// What this goal accepts (for Haul/Gather tasks): the items it names, and every category a storage container's
		// category rules take, each once, in rule order.
		std::vector<uint32_t>			  acceptedDefNameIds;
		std::vector<assets::ItemCategory> acceptedCategories;

		GoalOwner owner{}; // Which system created/owns this goal

		// Parent-child hierarchy (for craft → harvest/haul relationships)
		std::optional<uint64_t> parentGoalId;	 // Parent goal (e.g., Harvest/Haul → Craft)
		GoalStatus				status = GoalStatus::Available;

		// For Harvest goals: what item type is yielded when harvesting completes
		uint32_t yieldDefNameId = 0; // e.g., Tree yields Wood

		// A Marked goal's thing, set on Marked goals only. A player's or a field's mark's destination is where the thing
		// stands; another region's is a point inside its footprint, so its things rank by the trip there, as the build's
		// other work does.
		std::optional<MarkedThing> marked;

		// A foundation's construction Build umbrella: the candidate points its builders work from, spaced round the
		// footprint (construction/BuilderSpots.h). Set as the goal turns Available
		// and left unchanged until it stops being Available, so a spot's index names it for that whole time.
		// Empty on every other goal, a wall's or an opening's Build umbrella included.
		std::vector<world::WorldPoint> builderSpots;

		// A wall's Build umbrella: the sides of the wall its builders may stand on (construction/WallSides.h),
		// kept current with the built walls round it while the goal is Available. Empty on every other goal.
		std::vector<construction::WallStand> wallStands;
	};

	/// Player for a goal of no mark.
	[[nodiscard]] MarkedFor markedFor(const GoalTask& goal);

	/// What a mark adds to its work's score: for the player, or for a doorway to be kept clear. A site's ranks as its build,
	/// and a field's as plain gathering.
	[[nodiscard]] int16_t markBonusOf(const GoalTask& goal);

	/// Marks on placed things that fall under one row of the work table: those of one kind on one def, for one purpose.
	struct MarkedPlaceGroup {
		uint32_t  defNameId = 0;
		MarkedFor purpose = MarkedFor::Player;

		/// The group of a Marked goal; none for one on a creature.
		[[nodiscard]] static std::optional<MarkedPlaceGroup> of(const GoalTask& goal);

		friend bool operator==(const MarkedPlaceGroup&, const MarkedPlaceGroup&) = default;
	};

	/// Global registry of goal-level tasks
	/// Singleton - access via GoalTaskRegistry::Get()
	///
	/// THREAD SAFETY: This registry is NOT thread-safe. All methods must be called
	/// from the main game thread only.
	class GoalTaskRegistry {
	  public:
		// Singleton access
		static GoalTaskRegistry& Get();

		// Clear all goals and restart the id counters (for game restart)
		void clear();

		/// The next claim sequence number, unique until the next clear(). A task takes one at acceptance as
		/// both its claim instance id and its claim sequence (task-claims.md); 0 is never handed out. It
		/// lives here because it is colony state a save must keep.
		uint64_t allocateClaimSeq() { return nextClaimSeq++; }

		// --- Goal Management (called by goal systems: StorageGoalSystem, CraftingGoalSystem, etc.) ---

		/// Create a new goal task
		/// @param goal Goal parameters (id field will be overwritten)
		/// @return The assigned goal ID
		uint64_t createGoal(GoalTask goal);

		/// Update an existing goal in place (e.g., capacity changed).
		///
		/// CONTRACT: the updater may only mutate accepted-type and status fields
		/// (acceptedDefNameIds, acceptedCategories, status, ...).
		/// It must NOT change indexed identity fields (type, owner, destinationEntity,
		/// parentGoalId, marked); only the type index and the place index are reconciled here. To change
		/// identity, remove and recreate the goal.
		///
		/// @param goalId The goal to update
		/// @param updater Function to modify the goal
		void updateGoal(uint64_t goalId, const std::function<void(GoalTask&)>& updater);

		/// Move a goal under another parent (or none), keeping its id, so the work and claims on it carry on. A mark's takes
		/// `region` with it (none for the player's alone): the two say what the mark is for, which files it.
		void reparentGoal(uint64_t goalId, std::optional<uint64_t> parent, std::optional<EntityID> region);

		/// Remove a goal (e.g., storage destroyed). Never a mark's: that goes with its mark, through removeMarkGoal.
		void removeGoal(uint64_t goalId);

		/// Remove a mark's goal (GoalOwner::MarkRegistry): only MarkRegistry calls it, so a mark's goal goes without its mark
		/// only under a removed root (removeGoalWithChildren) or a clear, which MarkRegistry::forgetOrphans looks for.
		void removeMarkGoal(uint64_t goalId);

		/// Remove goal by destination entity (convenience for entity destruction)
		void removeGoalByDestination(EntityID destinationEntity);

		/// Moves whenever a goal is removed or the registry cleared, so whoever keeps something per goal knows when to
		/// drop what it kept for goals gone.
		[[nodiscard]] uint64_t removals() const { return removalCount; }

		/// Moves whenever a goal comes to be there to work at: made so, or no longer waiting for something. A poll that
		/// writes a goal as it was moves nothing. Starts over as the registry is cleared, as the goal ids do.
		[[nodiscard]] uint64_t openings() const { return openingCount; }

		/// Moves whenever the registry is cleared, after which goal ids are given out from 1 again, so whatever is kept
		/// per goal id must go whole rather than be read against the goals made since.
		[[nodiscard]] uint64_t clears() const { return clearCount; }

		// --- Queries ---

		/// Get a goal by ID
		[[nodiscard]] const GoalTask* getGoal(uint64_t goalId) const;

		/// Get mutable goal by ID (for systems that need to update goals)
		[[nodiscard]] GoalTask* getGoalMutable(uint64_t goalId);

		/// Get goal by destination entity
		[[nodiscard]] const GoalTask* getGoalByDestination(EntityID destinationEntity) const;

		/// Get all goals of a specific type
		[[nodiscard]] std::vector<const GoalTask*> getGoalsOfType(GoalType type) const;

		/// Call fn(const GoalTask&) for every goal of a type, in the order getGoalsOfType lists them,
		/// without building a list.
		template <typename Fn>
		void forEachGoalOfType(GoalType type, Fn&& fn) const {
			const auto it = typeToGoals.find(type);
			if (it == typeToGoals.end()) {
				return;
			}
			for (uint64_t goalId : it->second) {
				if (const auto goalIt = goals.find(goalId); goalIt != goals.end()) {
					fn(goalIt->second);
				}
			}
		}

		/// Appends to `out` the id of every goal but a mark's whose destinationPosition is within `meters` of `from`, in no
		/// order. Reads only the chunks round `from`, so goals far off cost it nothing. The marks, which can be thousands, are
		/// read by kind (forEachMarkedPlaceNearestFirst, forEachMarkedCreature).
		void goalsBesidesMarksWithin(world::WorldPoint from, float meters, std::vector<uint64_t>& out) const {
			goalsBesidesMarksByPlace.within(from, meters, out);
		}

		/// Call visit(const GoalTask&, float meters) for every Marked goal of mark kind `kind` on a placed thing in a group
		/// `takes(MarkedPlaceGroup)` holds for, nearest first from `from` (the lower id first between equals), until visit
		/// returns false. Marks of the other groups are never read. `meters` is the distance to the middle of the thing's
		/// place key cell (placeKeyCentre), within kPlaceKeyCentreReachMeters of the thing's own.
		template <typename Takes, typename Visit>
		void forEachMarkedPlaceNearestFirst(
			assets::EntryHandle<assets::MarkEntry> kind, world::WorldPoint from, Takes&& takes, Visit&& visit
		) const {
			const auto places = markedPlaces.find(kind.index);
			if (places == markedPlaces.end()) {
				return;
			}
			std::vector<const PointIndex*> taken;
			for (const MarkedPlaces& each : places->second) {
				if (takes(each.group)) {
					taken.push_back(&each.points);
				}
			}
			PointIndex::nearestFirst(taken, from, [&](uint64_t goalId, float meters) {
				const auto found = goals.find(goalId);
				return found == goals.end() || visit(found->second, meters);
			});
		}

		/// Call visit(MarkedPlaceGroup, const GoalTask&) for each group of the marks of `kind` on placed things, with one of
		/// its goals, in no order.
		template <typename Visit>
		void forEachMarkedPlaceGroup(assets::EntryHandle<assets::MarkEntry> kind, Visit&& visit) const {
			if (const auto places = markedPlaces.find(kind.index); places != markedPlaces.end()) {
				for (const MarkedPlaces& each : places->second) {
					visit(each.group, goals.at(*each.points.anyId()));
				}
			}
		}

		/// Call visit(const GoalTask&) for every Marked goal of mark kind `kind` on a creature, in id order.
		template <typename Visit>
		void forEachMarkedCreature(assets::EntryHandle<assets::MarkEntry> kind, Visit&& visit) const {
			for (const uint64_t goalId : markedCreatures) {
				if (const auto found = goals.find(goalId); found != goals.end() && found->second.marked->kind == kind) {
					visit(found->second);
				}
			}
		}

		/// Get total count of goals
		[[nodiscard]] size_t goalCount() const { return goals.size(); }

		/// Get count of goals by type
		[[nodiscard]] size_t goalCount(GoalType type) const;

		/// Get all goals owned by a specific system
		[[nodiscard]] std::vector<const GoalTask*> getGoalsByOwner(GoalOwner owner) const;

		/// Get count of goals by owner
		[[nodiscard]] size_t goalCount(GoalOwner owner) const;

		// --- Hierarchy queries ---

		/// Get all child goals of a parent goal
		[[nodiscard]] std::vector<const GoalTask*> getChildGoals(uint64_t parentId) const;

		/// The root of `goalId`'s hierarchy (itself when it has no parent): the goal in-flight claims
		/// count toward. 0 when `goalId` is not a goal.
		[[nodiscard]] uint64_t rootOf(uint64_t goalId) const;

		/// Whether `goalId`, or its root, is NowhereToStand: nothing toward it is offered, and a task serving it is
		/// dropped (rotatable-placed-items 12). False when `goalId` is not a goal.
		[[nodiscard]] bool nowhereToStand(uint64_t goalId) const;

		/// How many more of an item root goal `rootGoalId` needs, in items: its target minus what has
		/// landed at its destination (task-claims.md, Remaining need). A craft's target is the bill of
		/// materials of its station's next job against the station store; a construction umbrella's is
		/// the blueprint manifest against delivered[], while the umbrella accepts the item; a storage
		/// umbrella's is per `basis` against what the storage container holds, never past its physical room. Read
		/// from the world on each call, so a deposit or a consumed input shows at once. In-flight is
		/// not subtracted here (needLeft does). 0 for anything else.
		[[nodiscard]] uint32_t remainingNeed(World& world, uint64_t rootGoalId, uint32_t itemDefNameId, NeedBasis basis) const {
			return rootNeed(world, rootGoalId, itemDefNameId).left(basis);
		}

		/// remainingNeed on either basis. `totals` is as for storageLevelOf.
		[[nodiscard]] RootNeed
		rootNeed(World& world, uint64_t rootGoalId, uint32_t itemDefNameId, std::optional<CategoryTotals>* totals = nullptr) const;

		/// What a root still needs of an item that no other task is bringing: its remaining need, net of the in-flight claims of
		/// every task `exclude` leaves out (task-claims.md, Availability), those of the category's other items too toward a
		/// storage container that counts the category. Read from the world, as the deposit leg does; the AI asks its cache.
		[[nodiscard]] uint32_t needLeft(
			World& world, const ClaimIndex& claims, uint64_t rootGoalId, uint32_t itemDefNameId, NeedBasis basis, ClaimExclusion exclude
		) const;

		/// Remove a goal and all its children (cascade delete), a region's marks' goals under its root included. The goal
		/// itself is never a mark's.
		void removeGoalWithChildren(uint64_t goalId);

#ifdef DEVELOPMENT_BUILD
		/// Goals looked up by id (getGoal) since construction; tests read it to show a decision's do not grow with the marks.
		mutable uint64_t goalLookUps = 0;
#endif

	  private:
		GoalTaskRegistry() = default;

		// Goal storage
		std::unordered_map<uint64_t, GoalTask> goals; // goalId → goal

		// Index: destination entity → goalId
		std::unordered_map<EntityID, uint64_t> destinationToGoal;
		// Top-level goals on an entity. A mark's is told apart by its own data, one on a crate too, so the crate's placement
		// goal stands beside it. Only Marked goals are made top-level with no destination entity (GoalTaskRegistry.test.cpp
		// pins it).
		[[nodiscard]] static bool indexedByDestination(const GoalTask& goal) {
			return !goal.parentGoalId.has_value() && goal.destinationEntity != kInvalidEntity && goal.type != GoalType::Marked;
		}

		// Index: GoalType → set of goalIds
		std::unordered_map<GoalType, std::unordered_set<uint64_t>> typeToGoals;

		// Index: GoalOwner → set of goalIds
		std::unordered_map<GoalOwner, std::unordered_set<uint64_t>> ownerToGoals;

		// Index: parentGoalId → set of child goalIds
		std::unordered_map<uint64_t, std::unordered_set<uint64_t>> parentToChildren;

		// Index: Marked goals by the thing each is on, the placed things' by their mark kind's index and place so a
		// decision reads the few near a colonist of thousands, and the creatures' (which walk) by id.
		static constexpr world::CellSize kMarkedPlaceCellSize = *world::CellSize::fromMillimeters(16'000);
		struct MarkedPlaces {
			MarkedPlaceGroup group;
			PointIndex		 points{kMarkedPlaceCellSize};
		};
		/// Each kind's groups that have a mark: a few, however many the marks.
		std::unordered_map<uint32_t, std::vector<MarkedPlaces>> markedPlaces;
		std::set<uint64_t>						   markedCreatures;

		// Index: every goal but the marks' by its destinationPosition, in chunk-sized cells, so work is offered for the goals
		// near a colonist without reading the goals of places held far off.
		static constexpr world::CellSize kGoalPlaceCellSize = *world::CellSize::fromMillimeters(512'000);
		PointIndex						 goalsBesidesMarksByPlace{kGoalPlaceCellSize};

		// Next goal ID
		uint64_t nextGoalId = 1;

		uint64_t nextClaimSeq = 1;

		uint64_t removalCount = 0;
		uint64_t openingCount = 0;
		uint64_t clearCount = 0;

		// Internal helpers
		void eraseGoal(std::unordered_map<uint64_t, GoalTask>::iterator found);
		void addToIndices(const GoalTask& goal);
		void removeFromIndices(const GoalTask& goal);
		/// Set a mark's MarkedThing::purpose from its region and its parent, before it is indexed.
		void noteRoot(GoalTask& goal) const;
		void noteOpening(std::optional<GoalStatus> was, GoalStatus now);
	};

	/// How many more of an item a crafting station's next job needs: the recipe's count, all its lines together, less what the
	/// station store holds, 0 when the item is no input of it or nothing is queued. Of a group, only the material the unit in
	/// progress has settled on, or each it may still settle on (CraftingJob). A craft root's
	/// remaining need, and what a deposit into the station is metered to.
	[[nodiscard]] uint32_t craftStationNeed(World& world, EntityID station, uint32_t itemDefNameId);

	/// Goods bound for no goal that would still meet what the storage containers near a colonist are short of: lying loose,
	/// stored, or being cut to be left. One decision counts each the first time one of its cuts asks.
	struct GoodsAbout {
		/// A cut under way whose goods will be left where they are cut, and the most it gives.
		struct CutLeft {
			EntityID cutter = kInvalidEntity;
			uint32_t item = 0;
			uint32_t most = 0;
		};
		/// One item's goods against what is asked of it.
		struct Supply {
			uint32_t			  item = 0;
			bool				  withLoose = false; ///< what lies loose counts
			std::vector<uint32_t> asked;			 ///< by each storage root near him, in their order
			uint32_t			  met = 0;			 ///< of all that together, what the goods come to
			uint32_t			  ownAsked = 0;		 ///< what those roots together lack of the item's own minimums
			/// Of the same, what the goods of its category's other items come to, for the roots that would have either.
			std::optional<uint32_t> metByOthers;
		};
		std::vector<CutLeft> cutsLeft;
		/// The items there are any goods of, without what lies loose and with it.
		std::array<std::optional<std::vector<uint32_t>>, 2> items;
		std::vector<Supply>									supplies;
#ifdef DEVELOPMENT_BUILD
		/// Supplies worked out since construction; tests read it to show each is worked out once a decision.
		uint64_t suppliesCounted = 0;
#endif

		void clear();
	};

	/// GoalTaskRegistry::rootNeed answered once per (root, item) for one pass, filled the
	/// first time each is asked, with what a storage container holds of its categories counted once per root. A pass is one AI update. Deposits and consumed inputs land in
	/// ActionSystem or a goal system, outside it; the one thing inside it that changes a need is a
	/// colonist putting goods away in a storage container within reach as it drops a chain (storeOrDrop), and the AI
	/// then refreshes that storage container's root. Callers outside the pass (the deposit leg, a deposit) ask
	/// remainingNeed itself. The table keeps its storage across passes, so a warm pass allocates nothing.
	class RemainingNeedCache {
	  public:
		void invalidate();

		/// Work out again, from the world, every entry of this pass for `rootGoalId`.
		void refresh(World& world, uint64_t rootGoalId);

		[[nodiscard]] RootNeed of(World& world, uint64_t rootGoalId, uint32_t itemDefNameId);

		/// The root's remaining need, whatever is on its way.
		[[nodiscard]] uint32_t get(World& world, uint64_t rootGoalId, uint32_t itemDefNameId, NeedBasis basis) {
			return of(world, rootGoalId, itemDefNameId).left(basis);
		}

		/// GoalTaskRegistry::needLeft. `his` is as for arrivingAt.
		[[nodiscard]] uint32_t left(
			World& world, const ClaimIndex& claims, uint64_t rootGoalId, uint32_t itemDefNameId, NeedBasis basis, ClaimExclusion self,
			const Task* his = nullptr
		);

		/// What the decision under way has counted; the AI clears it before each colonist's work options.
		GoodsAbout goodsAbout;

#ifdef DEVELOPMENT_BUILD
		/// Needs worked out since construction; tests read it to show each is worked out once per pass.
		uint64_t computed = 0;
#endif

	  private:
		struct Slot {
			uint64_t root = 0;
			uint32_t item = 0;
			uint32_t pass = 0;
			RootNeed need;
		};
		/// What a storage root's container holds of its categories; only of one with a category's minimum or maximum.
		struct RootTotals {
			uint64_t					  root = 0;
			std::optional<CategoryTotals> totals;
		};
		void					 grow();
		[[nodiscard]] RootNeed read(World& world, uint64_t rootGoalId, uint32_t itemDefNameId);

		std::vector<Slot>		m_slots;
		std::vector<RootTotals> m_totals;
		uint32_t		  m_pass = 1;
		uint32_t		  m_used = 0;
	};

} // namespace ecs
