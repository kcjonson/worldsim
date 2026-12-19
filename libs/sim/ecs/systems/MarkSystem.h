#pragma once

// MarkSystem - keeps the colony's marks (MarkRegistry) true to the world: a mark goes with the thing it is on, and each
// mark's wait (no one knows it, no one has the tool, it regrows, no way to it) is read again as the colony changes. A
// harvest that lands on a marked thing completes its mark (ActionSystem calls harvested()).
// See /docs/technical/colony-orders.md (The mark store, Offering and ranking).

#include "../ISystem.h"
#include "../MarkRegistry.h"

#include <cstdint>

namespace assets {
	class PlacementExecutor;
}

namespace ecs {

	/// Priority 54: before the goal systems and the decision, after vision.
	class MarkSystem : public ISystem {
	  public:
		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 54; }
		[[nodiscard]] const char* name() const override { return "Mark"; }

		/// The placement index the marked things stand in. With none, no mark is dropped as gone and none waits to ripen.
		void setPlacementData(assets::PlacementExecutor* placementExecutor) { m_placementExecutor = placementExecutor; }

		[[nodiscard]] MarkRegistry&		  registry() { return m_registry; }
		[[nodiscard]] const MarkRegistry& registry() const { return m_registry; }

		/// A harvest landed on the thing at `target`: the work its mark asked for is done.
		void harvested(const PlaceKey& target);

	  private:
		/// The thing is no longer in its chunk's index (felled, cleared, removed). A chunk not placed says nothing.
		[[nodiscard]] bool	   targetGone(const Mark& mark) const;
		[[nodiscard]] MarkWait waitOf(const Mark& mark, double now) const;

		MarkRegistry			   m_registry;
		assets::PlacementExecutor* m_placementExecutor = nullptr;
		uint32_t				   m_frames = 0;
		/// The registry's version when the waits were last read; a mark placed or taken off reads them again at once.
		uint64_t m_waitsReadAt = 0;

		/// The waits read the colonists' memories and packs, so they are read every this many updates.
		static constexpr uint32_t kWaitInterval = 30;
	};

} // namespace ecs
