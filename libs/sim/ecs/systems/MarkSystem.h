#pragma once

// MarkSystem - keeps the colony's marks (MarkRegistry) true to the world: a player's mark goes with the thing it is on (a
// region's goes when the region's own scan no longer finds it), and each mark's wait (no one knows it, no one has the
// tool, it regrows, no way to it) is read again as the colony changes. A harvest that lands on a marked thing completes
// its mark, whoever owns it (ActionSystem calls harvested()), and so does a kill of a marked creature (killed()).
// See /docs/technical/colony-orders.md (The mark store, Offering and ranking).

#include "../ISystem.h"
#include "../MarkRegistry.h"
#include "../SpawnedThings.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets {
	class PlacementExecutor;
	struct EntryLibrary;
} // namespace assets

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

		/// The placement index the marked things stand in. With none, no mark is dropped as gone, none waits to ripen, and
		/// none is drawn by its thing (nor with no entries).
		void setPlacementData(assets::PlacementExecutor* placement) { placementExecutor = placement; }

		/// Draw each mark placed or taken off since the last call on the thing it is on, for a def that draws its own
		/// (PlacementExecutor::setMark). Runs in update and each frame before the world is drawn, so a mark placed while
		/// the game is paused shows at once.
		void drawMarks();

		/// The entries a region's marks take their kinds from. With none, a region marks nothing.
		void setEntries(const assets::EntryLibrary* library) { entries = library; }

		/// The kind of mark a region clears a thing of `defNameId` with: the one its harvestable's `order` names. Invalid for
		/// a thing nothing harvests, or with no entries (warned of once).
		[[nodiscard]] assets::EntryHandle<assets::MarkEntry> regionKindOf(uint32_t defNameId);

		[[nodiscard]] MarkRegistry&		  registry() { return marks; }
		[[nodiscard]] const MarkRegistry& registry() const { return marks; }

		/// A harvest landed on the thing at `target`, `removed` when the thing left the world: the work its mark asked
		/// for is done. A region's mark on a thing left standing (regrowing) stays; the region clears it.
		void harvested(const PlaceKey& target, bool removed);

		/// A kill landed on the marked creature: its mark is done.
		void killed(const MoverKey& creature);

		/// The spawned harvestables a mark may be on, brought up to date: what the order tools, the selection panel, and the
		/// badges find them by, as this system does.
		[[nodiscard]] const SpawnedHarvestables& spawnedHarvestables();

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

		/// The thing is neither in its chunk's index nor a spawned harvestable (felled, cleared, removed), or the creature no
		/// longer exists. A chunk not placed says nothing.
		[[nodiscard]] bool	   targetGone(const Mark& mark) const;
		void				   gatherColony(Colony& colony) const;
		[[nodiscard]] MarkWait waitOf(const Mark& mark, Colony& colony, double now) const;
		/// Read the waits of every mark, or with `unreadOnly` of the marks placed since the last reading.
		void readWaits(bool unreadOnly);

		MarkRegistry				marks;
		SpawnedHarvestables			spawned;
		assets::PlacementExecutor*	placementExecutor = nullptr;
		const assets::EntryLibrary* entries = nullptr;
		bool						warnedNoEntries = false;
		uint32_t					frames = 0;
		/// The registry's version when the waits were last read: a mark placed since has its wait read at once.
		uint64_t waitsReadAt = 0;

		/// The waits read the colonists' memories and packs, so they are read every this many updates.
		static constexpr uint32_t kWaitInterval = 30;
	};

} // namespace ecs
