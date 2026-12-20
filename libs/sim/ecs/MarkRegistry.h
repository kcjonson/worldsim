#pragma once

// The colony's marks: the things the player has asked to be chopped, harvested, mined, or hunted, each by the thing it is
// on: a placed thing by its place key, a creature by its entity. Each mark is a Marked goal in GoalTaskRegistry, made with the mark and
// removed with it, so the work is offered the way any goal's is. See /docs/technical/colony-orders.md (The mark store).

#include "EntityID.h"
#include "GoalTaskRegistry.h"
#include "PlaceKey.h"
#include "TargetIdentity.h"

#include <assets/Entries.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <variant>

namespace ecs {

	/// Who placed a mark. The player is the only owner so far; a region (a blueprint, later a field) owns the marks it
	/// clears its ground with.
	enum class MarkOwner : uint8_t { Player };

	/// Why a mark is not being worked, for its badge's hover; None while some colonist can take it.
	enum class MarkWait : uint8_t {
		None,
		Unseen,		 // no colonist knows the thing
		NeedsTool,	 // no colonist holds the tool its cut names
		NotRipe,	 // it regrows from a harvest
		Unreachable, // every colonist who knows it has found no way to it
	};

	[[nodiscard]] const char* markWaitName(MarkWait wait);

	struct Mark {
		MarkTarget target;
		/// Where the thing stands; for a creature, where it stood when marked (its Location is where it is now).
		world::WorldPoint					   position;
		uint32_t							   defNameId = 0;
		assets::EntryHandle<assets::MarkEntry> kind;
		/// When it was placed, on the simulation clock.
		double	  placedAt = 0.0;
		MarkOwner owner = MarkOwner::Player;
		uint64_t  goalId = 0;
		MarkWait  wait = MarkWait::None;
		/// Whether its wait has been read at least once since it was placed; MarkSystem reads a new mark's at once, the rest on its cadence.
		bool waitRead = false;

		/// The creature it is on; none for a placed thing.
		[[nodiscard]] const MoverKey* creature() const { return std::get_if<MoverKey>(&target); }
	};

	class MarkRegistry {
	  public:
		/// Mark the thing of `defNameId` at `position` with `kind`. A mark of the same kind already on it stays as it is (its
		/// goal and the work on it with it); one of another kind is replaced, its goal with it.
		const Mark& mark(assets::EntryHandle<assets::MarkEntry> kind, uint32_t defNameId, world::WorldPoint position, double now);

		/// Mark the creature `creature` (of `defNameId`, standing at `position`) with `kind`, as mark() marks a thing.
		const Mark& markCreature(
			assets::EntryHandle<assets::MarkEntry> kind,
			EntityID							   creature,
			uint32_t							   defNameId,
			world::WorldPoint					   position,
			double								   now
		);

		/// Take the mark off `target`, and its goal out of the registry; false when it had none.
		bool unmark(const MarkTarget& target);

		[[nodiscard]] const Mark* find(const MarkTarget& target) const;
		[[nodiscard]] bool		  marked(const MarkTarget& target) const { return find(target) != nullptr; }

		/// Record why the mark on `target` waits, and that it was read; its goal is Available while nothing stops the work (or only the way
		/// there, which each colonist finds for himself), Blocked while the thing is regrowing or wants a tool no one has,
		/// and NoSource while no one knows it.
		void setWait(const MarkTarget& target, MarkWait wait);

		/// Every mark: the placed things' in place key order, then the creatures'.
		[[nodiscard]] const std::map<MarkTarget, Mark>& all() const { return marks; }
		[[nodiscard]] bool							  empty() const { return marks.empty(); }
		[[nodiscard]] std::size_t					  size() const { return marks.size(); }
		/// How many things of `defNameId` are marked, so a query weighing marks reaches farther only for a definition with one.
		[[nodiscard]] uint32_t markedOf(uint32_t defNameId) const {
			const auto found = byDefinition.find(defNameId);
			return found != byDefinition.end() ? found->second : 0;
		}

		/// Moves whenever a mark is placed or taken off, so what is kept against the marks knows when to look again.
		[[nodiscard]] uint64_t version() const { return changes; }

		/// Take every mark off, and their goals out of the registry.
		void clear();

		/// Forget the mark on `target` without touching the goal registry, whose goal for it is already gone.
		void forget(const MarkTarget& target);

	  private:
		const Mark& place(
			assets::EntryHandle<assets::MarkEntry> kind,
			const MarkTarget&					   target,
			uint32_t							   defNameId,
			world::WorldPoint					   position,
			double								   now
		);

		/// Take the mark `found` out; its goal too when `withGoal`.
		void erase(std::map<MarkTarget, Mark>::iterator found, bool withGoal);

		std::map<MarkTarget, Mark>			   marks;
		std::unordered_map<uint32_t, uint32_t> byDefinition;
		uint64_t							   changes = 0;
	};

} // namespace ecs
