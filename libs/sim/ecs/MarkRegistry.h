#pragma once

// The colony's marks: the things the player has asked to be chopped, harvested, or mined, each by the thing it is on.
// Each mark is a Marked goal in GoalTaskRegistry, made with the mark and removed with it, so the work is offered the way
// any goal's is. See /docs/technical/colony-orders.md (The mark store).

#include "GoalTaskRegistry.h"
#include "PlaceKey.h"

#include <assets/Entries.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <map>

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
		PlaceKey							   target;
		world::WorldPoint					   position;
		uint32_t							   defNameId = 0;
		assets::EntryHandle<assets::MarkEntry> kind;
		/// When it was placed, on the simulation clock.
		double	  placedAt = 0.0;
		MarkOwner owner = MarkOwner::Player;
		uint64_t  goalId = 0;
		MarkWait  wait = MarkWait::None;
	};

	class MarkRegistry {
	  public:
		/// Mark the thing of `defNameId` at `position` with `kind`. A mark already on it is replaced, its goal with it.
		const Mark& mark(assets::EntryHandle<assets::MarkEntry> kind, uint32_t defNameId, world::WorldPoint position, double now);

		/// Take the mark off `target`, and its goal out of the registry; false when it had none.
		bool unmark(const PlaceKey& target);

		[[nodiscard]] const Mark* find(const PlaceKey& target) const;
		[[nodiscard]] bool		  marked(const PlaceKey& target) const { return find(target) != nullptr; }

		/// Record why the mark on `target` waits; its goal is Available while nothing stops the work (or only the way
		/// there, which each colonist finds for himself), Blocked while the thing is regrowing or wants a tool no one has,
		/// and NoSource while no one knows it.
		void setWait(const PlaceKey& target, MarkWait wait);

		/// Every mark, in place key order.
		[[nodiscard]] const std::map<PlaceKey, Mark>& all() const { return marks; }
		[[nodiscard]] bool							  empty() const { return marks.empty(); }
		[[nodiscard]] std::size_t					  size() const { return marks.size(); }

		/// Moves whenever a mark is placed or taken off, so what is kept against the marks knows when to look again.
		[[nodiscard]] uint64_t version() const { return changes; }

		/// Take every mark off, and their goals out of the registry.
		void clear();

		/// Forget the mark on `target` without touching the goal registry, whose goal for it is already gone.
		void forget(const PlaceKey& target);

	  private:
		std::map<PlaceKey, Mark> marks;
		uint64_t				 changes = 0;
	};

} // namespace ecs
