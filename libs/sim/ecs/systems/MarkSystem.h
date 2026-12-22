#pragma once

// MarkSystem - keeps the colony's marks (MarkRegistry) true to the world: a player's mark goes with the thing it is on (a
// region's goes when the region's own scan no longer finds it), and each mark's wait (no one knows it, no one has the
// tool, it regrows, no way to it) is read again when something it reads changes. A harvest that lands on a marked thing
// completes its mark, whoever owns it (ActionSystem calls harvested()), and so does a kill of a marked creature (killed()).
// Nothing is read per mark while nothing changes: each check is keyed to what can change its answer, and reads only the
// marks that change could reach.
// See /docs/technical/colony-orders.md (The mark store, Offering and ranking).

#include "../EntityID.h"
#include "../ISystem.h"
#include "../MarkRegistry.h"
#include "../SpawnedThings.h"

#include <world/chunk/ChunkCoordinate.h>

#include <cstdint>
#include <memory>
#include <ranges>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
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
		void setPlacementData(assets::PlacementExecutor* placement);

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

		/// How many marks have had their wait read, and their thing looked for, so far: a frame in which nothing changed
		/// adds to neither, however many marks there are. The dev API's what=marks view shows them.
		struct Reads {
			uint64_t waits = 0;
			uint64_t goneChecks = 0;
		};
		[[nodiscard]] const Reads& reads() const { return readCount; }

	  private:
		/// A colonist as the waits read him.
		struct Member {
			EntityID			   entity = kInvalidEntity;
			const Memory*		   memory = nullptr;
			const Inventory*	   inventory = nullptr;
			const SourceReachMemo* reach = nullptr;
		};

		/// What the waits were last read against for one colonist, so a change of his is read on just the marks it reaches.
		struct MemberSeen {
			EntityID entity = kInvalidEntity;
			bool	 hasReach = false;
			uint64_t memoryVersion = 0;	   // Memory::worldEntityChanges
			uint64_t sightingsVersion = 0; // Memory::dynamicEntityVersion
			uint64_t verdictsVersion = 0;  // SourceReachMemo::verdictChanges
		};

		/// An item def name and the tool type it provides (empty for none), so a pack is asked by comparing names rather
		/// than looking each up. A def's tool type is fixed once loaded.
		struct ItemTool {
			std::string item;
			std::string toolType;
		};

		/// The thing is neither in its chunk's index nor a spawned harvestable (felled, cleared, removed), or the creature no
		/// longer exists. A chunk not placed says nothing. Notes a thing only the spawned list holds, to be looked for again
		/// when that list changes.
		[[nodiscard]] bool targetGone(const Mark& mark);
		/// Settle each player's mark whose thing is gone, looking at the marks in `unread`, the mark on each thing the
		/// executor removed, those of a chunk whose index was stored again, those on a spawned thing when the spawned list
		/// changed, and those on creatures when one may have died.
		void settleGone(const std::vector<MarkTarget>& unread);
		/// The membership version of the index of `chunk`; 0 while none is stored.
		[[nodiscard]] uint64_t indexVersionOf(world::ChunkCoordinate chunk) const;

		/// The colonists into `colony`, by entity, each keeping the change logs the waits read.
		void gatherColony();
		/// The tool types the colony holds into `heldToolTypes`.
		void							 gatherHeldTools();
		[[nodiscard]] const std::string& toolTypeOf(const std::string& item);
		[[nodiscard]] bool				 colonyHolds(const std::string& tool) const;
		[[nodiscard]] MarkWait			 waitOf(const Mark& mark, double now);
		/// Read the waits of the marks in `unread`, and of those a change since the last reading reaches: in a colonist's
		/// memory, sightings, or route verdicts, in the tools the colony holds, a regrowth running out, or the colonists
		/// themselves (every mark then).
		void readWaits(const std::vector<MarkTarget>& unread);
		/// The creatures' marks: the tail of the registry's map.
		[[nodiscard]] auto creatureMarks() const {
			return std::ranges::subrange(marks.all().lower_bound(MarkTarget{MoverKey{}}), marks.all().end());
		}
		/// Queue the read of the mark a route verdict's key names, if one is on it.
		void queueVerdictRead(const PlaceKey& key, std::vector<MarkTarget>& toRead) const;

		MarkRegistry				marks;
		SpawnedHarvestables			spawned;
		assets::PlacementExecutor*	placementExecutor = nullptr;
		const assets::EntryLibrary* entries = nullptr;
		bool						warnedNoEntries = false;
		Reads						readCount;

		/// What the gone checks were last made against: the placement index, the removals it logged, each marked chunk's
		/// index membership version, the spawned list, and the Location pool (an entity destroyed takes its Location with
		/// it).
		const assets::PlacementExecutor*					 indexCheckedWith = nullptr;
		std::shared_ptr<uint64_t>							 removalCursor; // PlacementExecutor::RemovalCursor
		uint64_t											 indexRevisionSeen = 0;
		std::unordered_map<world::ChunkCoordinate, uint64_t> chunkVersions;
		uint64_t											 spawnedVersionSeen = 0;
		uint64_t											 locationsSeen = 0;
		/// The marked things only the spawned list holds.
		std::set<PlaceKey> heldBySpawned;

		/// What the waits were last read against: the colonists, the tools the colony holds (of each tool type a wait has
		/// asked), each not-ripe mark by when it ripens, and the placement index.
		std::vector<MemberSeen>				  membersSeen;
		std::unordered_map<std::string, bool> toolsHeld;
		std::vector<ItemTool>				  itemTools;
		/// This update's colonists and the tool types they hold, kept to reuse their storage.
		std::vector<Member>						colony;
		std::vector<std::string>				heldToolTypes;
		std::set<std::pair<double, MarkTarget>> ripening;
		const assets::PlacementExecutor*		waitsReadWith = nullptr;
	};

} // namespace ecs
