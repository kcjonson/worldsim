#pragma once

// MarkSystem - keeps the colony's marks (MarkRegistry) true to the world: a player's mark goes with the placed thing it is
// on (a region's goes when the region's own scan no longer finds it), one on a creature only with its death, and each mark's wait (no one knows it, no one who
// does could have the tool, it regrows, no way to it) is read again when something it reads changes. A harvest that lands on a marked thing
// completes its mark, whoever owns it (ActionSystem calls harvested()), and so does a kill of a marked creature (killed()).
// Nothing is read per mark while nothing changes: each check is keyed to what can change its answer, and reads only the
// marks that change could reach.
// See /docs/technical/colony-orders.md (The mark store, Offering and ranking).

#include "../EntityID.h"
#include "../ISystem.h"
#include "../MarkRegistry.h"
#include "../SpawnedThings.h"
#include "ObtainableTools.h"

#include <assets/Entries.h>
#include <assets/placement/RemovalCursor.h>

#include <ticks/Tick.h>

#include <world/chunk/ChunkCoordinate.h>

#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace assets {
	class PlacementExecutor;
} // namespace assets

namespace ecs {

	struct Memory;
	struct SourceReachMemo;

	/// Priority 54: before the goal systems and the decision, after vision.
	class MarkSystem : public ISystem {
	  public:
		/// Updates from one asking after the tools marks wait for to the next: once a colonist could have one, its marks are
		/// offered up to half a second of play later.
		static constexpr std::uint32_t kToolUpdates = ticks::updatesFor(0.5);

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

		/// The kind of mark a region clears a thing of `defNameId` with: the one its harvestable's `order` names, else the
		/// region's own kind for what it can do (MarkEntry::regionOnly), as something carried. Invalid for a thing with
		/// neither, or with no entries (warned of once).
		[[nodiscard]] assets::EntryHandle<assets::MarkEntry> regionKindOf(uint32_t defNameId);

		/// The kind of mark a region has a crate carried off with. Invalid with no entries.
		[[nodiscard]] assets::EntryHandle<assets::MarkEntry> crateKind() const;

		[[nodiscard]] MarkRegistry&		  registry() { return marks; }
		[[nodiscard]] const MarkRegistry& registry() const { return marks; }

		/// A harvest landed on the thing at `target`, `removed` when the thing left the world: the work its mark asked
		/// for is done. A region's mark on a thing left standing (regrowing) stays; the region clears it.
		void harvested(const PlaceKey& target, bool removed);

		/// A creature died: the mark on it, if any, is done. Nothing else ends a creature's mark but the player, since one that
		/// leaves the simulation may come back.
		void killed(const AnimalKey& creature);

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

		/// The thing is neither in its chunk's index nor a spawned harvestable (felled, cleared, removed). A chunk not placed
		/// says nothing, and a creature is never gone this way (killed). Notes a thing only the spawned list holds, to be
		/// looked for again when that list changes.
		[[nodiscard]] bool targetGone(const Mark& mark);
		/// Settle each player's mark whose thing is gone, looking at the marks in `unread`, the mark on each thing the
		/// executor removed, those of a chunk whose index was stored again, and those on a spawned thing when the spawned list
		/// changed.
		void settleGone(const std::vector<MarkTarget>& unread);
		/// The membership version of the index of `chunk`; 0 while none is stored.
		[[nodiscard]] uint64_t indexVersionOf(world::ChunkCoordinate chunk) const;

		/// The colonists into `colony`, by entity, each keeping the change logs the waits read.
		void gatherColony();
		/// The row of the work table marks alike fall under, by their kind, their thing, and what they are for.
		struct MarkRow {
			assets::EntryHandle<assets::MarkEntry> kind;
			uint32_t							   defNameId = 0;
			MarkedFor							   purpose = MarkedFor::Player;
			assets::EntryHandle<assets::WorkRow>   row;
			/// Which of `colony` the player lets do its work.
			std::vector<bool> may;
			/// `may` is not what the waits were last read against.
			bool changed = false;
		};
		/// The row of `mark`, worked out the first time one like it is asked about; null with no entries.
		[[nodiscard]] const MarkRow* rowOf(const Mark& mark);
		/// Which of `colony`, in its order, may do the work of `row`.
		[[nodiscard]] std::vector<bool> whoMayWork(assets::EntryHandle<assets::WorkRow> row) const;
		/// How each of `colony`, in its order, could come by a tool of `toolType` (ObtainableTools::waysTo).
		[[nodiscard]] std::vector<ToolWays> toolWays(ObtainableTools& tools, const std::string& toolType) const;
		[[nodiscard]] MarkWait			waitOf(const Mark& mark, double now, ObtainableTools& tools);
		/// Read the waits of the marks in `unread`, and of those a change since the last reading reaches: in a colonist's
		/// memory, sightings, or route verdicts, in which wild animals are simulated, in who could have the tools their cuts take
		/// or may do their work, a regrowth running out, or the colonists themselves (every mark then).
		void readWaits(const std::vector<MarkTarget>& unread);
		/// Queue the read of the mark a route verdict's key names, if one is on it, and of a crate's lying at the point it names.
		void queueVerdictRead(const PlaceKey& key, std::vector<MarkTarget>& toRead) const;

		MarkRegistry				marks;
		SpawnedHarvestables			spawned;
		assets::PlacementExecutor*	placementExecutor = nullptr;
		const assets::EntryLibrary* entries = nullptr;
		bool						warnedNoEntries = false;
		Reads						readCount;

		/// What the gone checks were last made against: the placement index, the removals it logged, each marked chunk's
		/// index membership version, and the spawned list.
		const assets::PlacementExecutor*					 indexCheckedWith = nullptr;
		assets::RemovalCursor								 removalCursor;
		uint64_t											 indexRevisionSeen = 0;
		std::unordered_map<world::ChunkCoordinate, uint64_t> chunkVersions;
		uint64_t											 spawnedVersionSeen = 0;
		/// The marked things only the spawned list holds.
		std::set<PlaceKey> heldBySpawned;

		/// What the waits were last read against: the colonists, how each could come by a tool of each type a wait has asked
		/// (toolWays), who may do each row of work a wait on a tool has asked about, each not-ripe mark by when it ripens, the
		/// wild animals simulated, and the placement index.
		std::vector<MemberSeen>							   membersSeen;
		std::unordered_map<std::string, std::vector<ToolWays>> waysToTool;
		std::uint32_t										   updatesSinceTools = 0;
		ReachMemory											   reachMemory;
		std::vector<MarkRow>							   markRows;
		uint64_t										   prioritiesSeen = 0; // workPrioritiesRevision
		/// This update's colonists, kept to reuse its storage.
		std::vector<Member>						colony;
		std::set<std::pair<double, MarkTarget>> ripening;
		uint64_t								animalsSeen = 0; // LiveAnimals::version
		const assets::PlacementExecutor*		waitsReadWith = nullptr;
	};

} // namespace ecs
