#pragma once

// MarkSystem - keeps the colony's marks (MarkRegistry) true to the world: a mark goes with the thing it is on, and each
// mark's wait (no one knows it, no one has the tool, it regrows, no way to it) is read again as the colony changes. A
// harvest that lands on a marked thing, or a kill of a marked creature, completes its mark (ActionSystem calls completed()).
// See /docs/technical/colony-orders.md (The mark store, Offering and ranking).

#include "../ISystem.h"
#include "../MarkRegistry.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets {
	class PlacementExecutor;
}

namespace ecs {

	struct Inventory;
	struct Memory;
	struct SourceReachMemo;

	/// Priority 54: before the goal systems and the decision, after vision.
	class MarkSystem : public ISystem {
	  public:
		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 54; }
		[[nodiscard]] const char* name() const override { return "Mark"; }

		/// The placement index the marked things stand in. With none, no mark is dropped as gone and none waits to ripen.
		void setPlacementData(assets::PlacementExecutor* placement) { placementExecutor = placement; }

		[[nodiscard]] MarkRegistry&		  registry() { return marks; }
		[[nodiscard]] const MarkRegistry& registry() const { return marks; }

		/// A harvest landed on the thing at `target`, or a kill on the creature: the work its mark asked for is done.
		void completed(const MarkTarget& target);

	  private:
		/// What one reading of the waits asks of the colony, gathered once for every mark it reads.
		struct Colony {
			struct Member {
				const Memory*		   memory = nullptr;
				const Inventory*	   inventory = nullptr;
				const SourceReachMemo* reach = nullptr;
			};
			std::vector<Member> members;
			/// Whether some member holds each tool type asked so far.
			std::unordered_map<std::string, bool> toolHeld;
		};

		/// The thing is no longer in its chunk's index (felled, cleared, removed), or the creature no longer exists. A chunk
		/// not placed says nothing.
		[[nodiscard]] bool	   targetGone(const Mark& mark) const;
		void				   gatherColony(Colony& colony) const;
		[[nodiscard]] MarkWait waitOf(const Mark& mark, Colony& colony, double now) const;
		/// Read the waits of every mark, or with `unreadOnly` of the marks placed since the last reading.
		void readWaits(bool unreadOnly);

		MarkRegistry			   marks;
		assets::PlacementExecutor* placementExecutor = nullptr;
		uint32_t				   frames = 0;
		/// The registry's version when the waits were last read: a mark placed since has its wait read at once.
		uint64_t waitsReadAt = 0;

		/// The waits read the colonists' memories and packs, so they are read every this many updates.
		static constexpr uint32_t kWaitInterval = 30;
	};

} // namespace ecs
