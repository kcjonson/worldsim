#pragma once

// The colony's side of the player's work table: for each row, how much work of it is open, who may do it, and why it
// isn't moving. Open work is counted from the goals themselves and not from what a decision offered, since forbidden work
// is never offered. Only what the colony's members know of counts, read as the crafting and storage dialogs read it.
//
// A count reads every goal and storage container, so it is taken on a slow clock or when somebody asks
// (WorkHistorySystem), never by a decision.
//
// See /docs/design/game-systems/colonists/work-priorities.md (Row headings: demand and supply; Why a row isn't moving).

#include "EntityID.h"
#include "systems/ColonyHarvest.h"

#include <assets/Entries.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ecs {

	class World;

	/// Whether a colonist is idle: no task, no need he is meeting, and nothing holding him (a task with a reason and no
	/// chain waits for ground to walk on). Walking to work, waiting on inputs, and sleeping are all a chain he is on. His
	/// roster card reads "Idle" exactly when this holds.
	[[nodiscard]] bool isIdle(const World& world, EntityID colonist);

	/// Whether his last decision found him nothing to do: idle, or passing the time on an idle row's chain (a wander).
	/// Never one under the player's control, who makes none.
	[[nodiscard]] bool foundNoWork(const World& world, EntityID colonist);

	/// A piece of open work.
	struct OpenWork {
		assets::EntryHandle<assets::WorkRow> row;
		/// The goal it is done for, and the root of that goal.
		uint64_t goalId = 0;
		uint64_t rootGoalId = 0;
		/// The item it brings; 0 for work that brings none, and for a mark's.
		uint32_t item = 0;
	};

	struct OpenWorkCount {
		std::vector<OpenWork> work;
		/// How many pieces each row holds, by its index: a row above others holds theirs too.
		std::vector<uint32_t> open;

		/// What the count read.
		struct Reads {
			uint32_t goals = 0;
			/// Storage containers listed for what they hold, once a count.
			uint32_t storageContainers = 0;
			/// Times a storage container was asked what room it has for an item.
			uint32_t roomChecks = 0;
			/// Remembered loose piles looked up for how much they hold.
			uint32_t piles = 0;
		} reads;
	};

	/// The open work the colony knows of:
	///   - a mark, a structure to raise or take down, a thing to place, and a station with a job: one each
	///   - an item a build site or a station is short of: one supply while some of it is in stock or on its way in, and one
	///     cut while it is still short after that and a colonist knows where to cut some
	///   - a storage container and an item it has room for: one supply while any is lying loose or in a container it takes
	///     from, and one cut while it is short of its minimum after that
	/// Goods in stock count toward one destination, so one pile two containers would take is one piece of work.
	[[nodiscard]] OpenWorkCount countOpenWork(World& world, const assets::EntryLibrary& library);

	/// Why open work isn't moving. In the order asked: the first that holds is the one given.
	enum class WorkStall : uint8_t {
		None,
		NobodyAllowed,
		Missing,	 // a tool or an input
		NotReady,	 // waits on other work or on time: ground to clear, a wall to stand on, a plant to ripen
		Unreachable, // no colonist allowed it can get to it
		EveryoneBusy // the colonists allowed it are on something else
	};

	struct MissingForWork {
		/// The type of tool ("Axe") it wants, or the item it is short of.
		std::string tool;
		uint32_t	item = 0;

		friend auto operator<=>(const MissingForWork&, const MissingForWork&) = default;
	};

	struct WorkStallReason {
		WorkStall stall = WorkStall::None;
		/// What is missing, each once; empty for any other reason.
		std::vector<MissingForWork> missing;
	};

	/// Why the open work of a row isn't moving, worked out from one count. Each piece is judged once, when first asked about.
	class WorkStalls {
	  public:
		WorkStalls(World& world, const assets::EntryLibrary& library, const OpenWorkCount& count);

		/// The reason for `row`, and what is under it, when nobody is on it. A reason stands only while it holds up every
		/// piece: with one a colonist could take, everyone is busy. None for a row with nothing open.
		[[nodiscard]] WorkStallReason of(assets::EntryHandle<assets::WorkRow> row);

	  private:
		struct Allowed {
			std::vector<EntityID> colonists;
			/// What cutting they could do between them.
			ColonyHarvest harvest;
		};

		[[nodiscard]] const Allowed&		 allowedOn(assets::EntryHandle<assets::WorkRow> row);
		[[nodiscard]] const WorkStallReason& judge(std::size_t index);
		[[nodiscard]] WorkStallReason		 reasonFor(const OpenWork& work);
		[[nodiscard]] bool					 canReach(EntityID colonist, const OpenWork& work) const;

		World&										world;
		const assets::EntryLibrary&					library;
		const OpenWorkCount&						count;
		std::vector<std::optional<WorkStallReason>> judged;
		std::unordered_map<uint32_t, Allowed>		allowed;
	};

	/// The rows work or a need can fall under, by index: a row that only holds others takes none itself, so its own cell
	/// says nothing of who may do what is under it.
	[[nodiscard]] std::vector<bool> rowsTakingWork(const assets::EntryLibrary& library);

} // namespace ecs
