#pragma once

// The colony's marks: the things to be chopped, harvested, mined, dug, or hunted, each by the thing it is on: a placed thing by
// its place key, a creature by its animal key, which outlasts its entity. The player marks things, and a region (a foundation blueprint) marks the placed
// things that stand on the ground it clears.
// Each mark is a Marked goal in GoalTaskRegistry, made with the mark and removed with it, so the work is offered the way
// any goal's is. See /docs/technical/colony-orders.md (The mark store, Region marks).

#include "EntityID.h"
#include "GoalTaskRegistry.h"
#include "PlaceKey.h"
#include "TargetIdentity.h"

#include <assets/Entries.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace ecs {

	/// Who a mark's goal and work answer to: a region while any owns it, else the player.
	enum class MarkOwner : uint8_t { Player, Region };

	/// Why a mark is not being worked, for its badge's hover; None while some colonist can take it.
	enum class MarkWait : uint8_t {
		None,
		Unseen,		 // no colonist knows the thing
		NeedsTool,	 // nobody who knows it and may cut it, or knows it while none of them may, has the tool its cut names or could get one
		NotRipe,	 // it regrows from a harvest
		Unreachable, // every colonist who knows it has found no way to it
		NoSpot,		 // a thing to carry off, with no ground to set it down on
	};

	[[nodiscard]] const char* markWaitName(MarkWait wait);

	struct Mark {
		/// The thing it is on, and where that stands; for a creature, where it stood when marked (its Location is where it is
		/// now, while it is simulated).
		MarkTarget							   target;
		world::WorldPoint					   position;
		uint32_t							   defNameId = 0;
		assets::EntryHandle<assets::MarkEntry> kind;
		/// When it was placed, on the simulation clock.
		double placedAt = 0.0;
		/// The player marked it.
		bool byPlayer = false;
		/// The regions that mark it, by their entity, lowest first. The first one's root goal is its goal's parent.
		std::vector<EntityID> regions;
		/// Where a thing a region has carried off is set down (RegionThing::setDownAt).
		std::optional<world::WorldPoint> setDownAt;
		/// The crate it is on (RegionThing::crate).
		EntityID						 crate = kInvalidEntity;
		uint64_t						 goalId = 0;
		MarkWait						 wait = MarkWait::None;

		[[nodiscard]] MarkOwner owner() const { return regions.empty() ? MarkOwner::Player : MarkOwner::Region; }

		/// The creature it is on; none for a placed thing.
		[[nodiscard]] const AnimalKey* creature() const { return std::get_if<AnimalKey>(&target); }
	};

	/// A region that clears its ground through marks: a foundation blueprint, or a built door's doorway, by its entity. Its
	/// marks' goals are children of its root goal, if it has one, so their work falls under the region's row, and what their
	/// cuts can't carry off drops where it stood.
	struct MarkRegion {
		EntityID				owner = kInvalidEntity;
		std::optional<uint64_t> rootGoalId; // none for a doorway, which no work waits on
		FootprintBounds footprint;
	};

	/// A thing on a region's ground, as the region's scan found it.
	struct RegionThing {
		assets::EntryHandle<assets::MarkEntry> kind;
		uint32_t							   defNameId = 0;
		world::WorldPoint					   position;
		/// The ground off the region to set it down on, for a thing carried off rather than cut; none while there is none.
		std::optional<world::WorldPoint> setDownAt = std::nullopt;
		/// The packaged thing it is; none for anything else. Its mark's goal names it, since a crate is known by
		/// its entity (Memory::knownCrates), apart from the things remembered by place.
		EntityID crate = kInvalidEntity;

		bool operator==(const RegionThing&) const = default;
	};

	static_assert(
		std::is_same_v<std::variant_alternative_t<0, MarkTarget>, PlaceKey> &&
			std::is_same_v<std::variant_alternative_t<1, MarkTarget>, AnimalKey>,
		"a placed thing's mark sorts before every creature's"
	);

	class MarkRegistry {
	  public:
		/// The player marks the thing of `defNameId` at `position` with `kind`. A mark of the same kind already on it stays
		/// as it is (its goal and the work on it with it); one of another kind is replaced, its goal with it. A thing a
		/// region marks keeps the region's kind and goal, and is the player's too.
		const Mark& mark(assets::EntryHandle<assets::MarkEntry> kind, uint32_t defNameId, world::WorldPoint position, double now);

		/// Take the player's mark off `target`; false when it had none. A region's mark on it stays: only reshaping or
		/// removing the region takes that off.
		bool unmark(const MarkTarget& target);

		/// Called with each mark of the player's that unmark has taken off, and never for one whose work is done (settle).
		void setUnmarkedCallback(std::function<void(const Mark& mark)> callback) { onUnmarked = std::move(callback); }

		/// Take every player's mark off, as unmark does each; how many there were.
		std::size_t unmarkAll();

		/// The work on `target` is done, or the thing is gone: its mark goes, whoever owns it, its goal with it.
		bool settle(const MarkTarget& target);

		/// Match the marks `region` owns to `things`, what stands on its ground now: each is marked for it, and each it
		/// marked that is no longer listed and that no other part holds is let go. A thing the player marked keeps his kind.
		/// Its marks' goals follow its root goal and footprint when either moved. Of two crates of one kind on one spot, one is
		/// marked at a time, whichever regions they lie in. A region looked over a part at a time gives the number of the part `things`
		/// stand on, and its marks on the others stay.
		void keepRegion(const MarkRegion& region, std::span<const RegionThing> things, double now, std::size_t part = 0);

		/// Let go every mark `owner`'s region holds, and forget the region.
		void dropRegion(EntityID owner);

		/// How many things `owner`'s region marks.
		[[nodiscard]] std::size_t regionMarkCount(EntityID owner) const;

		/// The player marks the creature `creature` (of `defNameId`, standing at `position`) with `kind`, as mark() marks a
		/// thing. No region marks a creature.
		const Mark& markCreature(
			assets::EntryHandle<assets::MarkEntry> kind,
			const AnimalKey&					   creature,
			uint32_t							   defNameId,
			world::WorldPoint					   position,
			double								   now
		);

		[[nodiscard]] const Mark* find(const MarkTarget& target) const;
		[[nodiscard]] bool		  marked(const MarkTarget& target) const { return find(target) != nullptr; }

		/// Record why the mark on `target` waits; its goal is Available while nothing stops the work (or only the way
		/// there, which each colonist finds for himself), Blocked while the thing is regrowing or wants a tool no one has,
		/// and NoSource while no one knows it.
		void setWait(const MarkTarget& target, MarkWait wait);

		/// Every mark: the placed things' in place key order, then the creatures' (MarkTarget's alternatives in that order,
		/// asserted above the class).
		[[nodiscard]] const std::map<MarkTarget, Mark>& all() const { return marks; }
		/// The creatures' marks: the map's tail.
		[[nodiscard]] auto creatures() const { return std::ranges::subrange(marks.lower_bound(MarkTarget{kBeforeAnimals}), marks.end()); }
		[[nodiscard]] bool								empty() const { return marks.empty(); }
		[[nodiscard]] std::size_t						size() const { return marks.size(); }
		/// How many things of `defNameId` are marked, so a query weighing marks reaches farther only for a definition with one.
		[[nodiscard]] uint32_t markedOf(uint32_t defNameId) const {
			const auto found = byDefinition.find(defNameId);
			return found != byDefinition.end() ? found->second : 0;
		}

		/// Moves whenever a mark is placed or taken off, so what is kept against the marks knows when to look again.
		[[nodiscard]] uint64_t version() const { return changes; }

		/// A mark placed or taken off: the thing, and the kind it carries now (not valid once none).
		struct Change {
			world::WorldPoint					   position;
			uint32_t							   defNameId = 0;
			assets::EntryHandle<assets::MarkEntry> kind;
		};

		/// The marks placed and taken off since the last call, oldest first, for what draws them (MarkSystem::drawMarks).
		[[nodiscard]] std::vector<Change> takeChanges() { return std::exchange(drawChanges, {}); }

		/// The marks placed, or whose owners changed, since the last call, oldest first (one may come twice, or be gone
		/// since): MarkSystem reads their waits, and whether a player's thing still stands, at once. MarkSystem owns this
		/// registry and drains it every update; while the game is paused it holds the marks placed meanwhile, as the draw
		/// changes do, so it is bounded by what the player marks.
		[[nodiscard]] std::vector<MarkTarget> takeUnread() { return std::exchange(unread, {}); }

		/// The marked placed things of each chunk they stand in, whoever owns them, so what is kept against a chunk's index
		/// visits only the marks of a chunk whose index changed.
		[[nodiscard]] const std::unordered_map<world::ChunkCoordinate, std::set<PlaceKey>>& placedByChunk() const { return byChunk; }

		/// Forget each mark whose goal is gone, or whose goal id names another goal now, looking only when the goal
		/// registry removed a goal since the last call: at every mark after it was cleared (goal ids start over then),
		/// otherwise at the marks of a region whose root goal is gone (a site's goals removed with their children). The
		/// player's own marks' goals have no parent and only this registry removes them, so nothing else orphans them.
		void forgetOrphans();

		/// Take every mark off, and their goals out of the registry.
		void clear();

		/// Forget the mark on `target` without touching the goal registry, whose goal for it is already gone.
		void forget(const MarkTarget& target);

	  private:
		struct RegionMarks {
			MarkRegion region;
			/// The places its things lie at, each with the crate there, the one marked if it is among them. A place on the
			/// line between two parts may be in both.
			std::map<std::size_t, std::map<PlaceKey, EntityID>> thingsByPart;
		};

		/// The player marks `target`, as mark() and markCreature() say.
		const Mark& place(
			assets::EntryHandle<assets::MarkEntry> kind,
			const MarkTarget&					   target,
			uint32_t							   defNameId,
			world::WorldPoint					   position,
			double								   now
		);
		/// Take the mark `found` out; its goal too when `withGoal`.
		void erase(std::map<MarkTarget, Mark>::iterator found, bool withGoal);
		/// Give `mark` the goal its owners call for: a child of its first region's root, or a goal of its own for the
		/// player's alone. A goal of the right kind keeps its id, moved under the right parent and given the region's
		/// footprint only where they changed; one of another kind is replaced.
		void placeGoal(Mark& mark);
		/// Take `owner` off the mark on `target`, and the mark out when nobody owns it any more.
		void releaseRegion(EntityID owner, const PlaceKey& target);

		/// `target` is to be read: placed, or its owners changed.
		void touch(const MarkTarget& target) { unread.push_back(target); }

		std::map<MarkTarget, Mark>									   marks;
		std::map<EntityID, RegionMarks>								   regions;
		std::unordered_map<uint32_t, uint32_t>						   byDefinition;
		std::unordered_map<world::ChunkCoordinate, std::set<PlaceKey>> byChunk;
		uint64_t													   changes = 0;
		std::function<void(const Mark& mark)>						   onUnmarked;
		std::vector<Change>											   drawChanges;
		std::vector<MarkTarget>										   unread;
		/// The goal registry's removals and clears when forgetOrphans last looked.
		uint64_t goalRemovalsSeen = 0;
		uint64_t goalClearsSeen = 0;
	};

} // namespace ecs
