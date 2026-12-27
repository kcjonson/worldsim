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
#include "PlaceKey.h"
#include "StorageLevels.h"
#include "systems/ObtainableTools.h"

#include <assets/AssetDefinition.h>
#include <assets/Entries.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecs {

	class ClaimIndex;
	struct EvaluatedOption;
	struct GoalTask;
	struct Inventory;
	struct Memory;
	struct SourceReachMemo;
	class World;

	/// Whether a colonist stands with nothing to do: no chain, and nothing holding him (a task with a reason and no chain
	/// waits for ground to walk on). His roster card reads "Idle" exactly when this holds. It isn't the table's idle: a
	/// drafted colonist stands, and one out of work wanders.
	[[nodiscard]] bool standsIdle(const World& world, EntityID colonist);

	/// Whether his last decision found him no work: he stands, or an idle row's chain has him, all of which rank under any
	/// work. Never one under the player's control, who makes none.
	[[nodiscard]] bool foundNoWork(const World& world, EntityID colonist);

	/// Whether a colonist is idle, as the work table counts it: out of work. His last decision found him none, and he is
	/// doing nothing for a need (gathering his next meal) and has none he looked to meet and couldn't. One out of work
	/// nearly always wanders, so his card reads "Wandering".
	[[nodiscard]] bool isIdle(const World& world, const assets::EntryLibrary& library, EntityID colonist);

	/// The level of each category that `container` takes anything of and keeps a minimum of, with nothing of any one item in
	/// it: what is there, and what the category is short of. `totals` is as for storageLevelOf.
	[[nodiscard]] std::vector<StorageLevel> categoriesKept(
		const World& world, const assets::AssetRegistry& registry, EntityID container, std::optional<CategoryTotals>* totals = nullptr
	);

	/// A piece of open work.
	struct OpenWork {
		assets::EntryHandle<assets::WorkRow> row;
		/// The goal it is done for, and the root of that goal.
		uint64_t goalId = 0;
		uint64_t rootGoalId = 0;
		/// The item it brings; 0 for work that brings none, and for a mark's.
		uint32_t item = 0;
		/// For a cut, a definition it would be of; 0 for other work.
		uint32_t source = 0;
		/// The storage containers it would take from.
		std::vector<PlaceKey> stores;
		/// Where things of somebody's lie that it takes by their ids.
		std::vector<PlaceKey> ownedPlaces;
		/// The roots of the other storage containers such a thing could go to, for somebody who can't get to this one.
		std::vector<uint64_t> otherRoots;
		/// Some of it is in a colonist's hands or pack, on its way in.
		bool inHand = false;
	};

	struct OpenWorkCount {
		std::vector<OpenWork> work;
		/// How many pieces each row holds, by its index: a row above others holds theirs too.
		std::vector<uint32_t> open;
		/// The items a craft or a build waits on that the colony hasn't got, by its goal: nothing in stock, or on its way
		/// in, is left for them.
		std::map<uint64_t, std::vector<uint32_t>> missing;
		/// The item group a craft waits to have enough of one item of, by its goal: "cloth", for a shirt of any.
		std::map<uint64_t, std::string> missingGroup;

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
	///   - an item a build site or a station is short of: one supply while some of it is in stock, and one cut while it is
	///     still short after that and a colonist knows where to cut some
	///   - a storage container and an item it has room for: one supply while any is lying loose or in a container it takes
	///     from, and one cut while it is short of its minimum after that; what only its category is short of is one cut,
	///     whatever it could be of, or one for each item somebody is already cutting toward it
	///   - a storage container and an item some of which is somebody's and belongs in it (StorageGoalSystem::ownedHauls): one
	///     supply, the same one as for shared goods of the item
	/// Goods in stock count toward one destination, so one pile two containers would take is one piece of work: a craft or a
	/// build before a storage container, and those by destinationRank, one short of its minimum before the rest. Goods in
	/// hand come off what is wanted and are the work of whoever holds them, in his row: a feller carrying in what he cut is
	/// still on the one cut. Nothing is brought to a station or a container nobody can stand at.
	[[nodiscard]] OpenWorkCount countOpenWork(World& world, const assets::EntryLibrary& library);

	/// Why open work isn't moving. A row with several pieces gives the first of these that any of them has, with two
	/// exceptions: NobodyAllowed only when they all have it, and EveryoneBusy as soon as one does.
	enum class WorkStall : uint8_t {
		None,
		NobodyAllowed,
		YetToLook,	 // one allowed it who is out of work hasn't decided since the player last changed what he may do, or ever
		Missing,	 // a tool nobody allowed it who knows of it has or could get, or an input the colony hasn't got
		NotReady,	 // waits on other work or on time: ground to clear, inputs still to be carried in, a plant to ripen
		NoRoom,		 // those allowed it who are out of work can't carry any, or its storage container hasn't room for a cut
		Unseen,		 // no colonist allowed it has seen what it takes
		Unreachable, // no colonist allowed it can get to it
		EveryoneBusy // the colonists allowed it are on something else
	};

	struct MissingForWork {
		/// The type of tool ("Axe") it wants, or the item it is short of, or the item group ("cloth") it hasn't enough of any
		/// one item of.
		std::string tool;
		uint32_t	item = 0;
		std::string group;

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
		/// What the judging read.
		struct Reads {
			/// Times a colonist was asked about a piece: whether he has seen it, and has a way to it.
			uint32_t sightings = 0;
			/// Times one was asked whether he could have the tool a definition's cut takes.
			uint32_t tools = 0;
			/// Options of last decisions, each read once however many pieces are asked about.
			uint32_t options = 0;
		};

		WorkStalls(World& world, const assets::EntryLibrary& library, const OpenWorkCount& count);

		/// The reason for `row`, and what is under it, when nobody is on it (WorkStall); None for a row with nothing open.
		[[nodiscard]] WorkStallReason of(assets::EntryHandle<assets::WorkRow> row);
		/// What keeps one colonist from the open work of `row`: the same, judged as if the colony were only him. A tool lying
		/// loose or in storage counts for him, one somebody else holds doesn't. So NobodyAllowed is that he isn't allowed any
		/// of what is open, and EveryoneBusy that he could do some.
		[[nodiscard]] WorkStallReason of(assets::EntryHandle<assets::WorkRow> row, EntityID colonist);
		/// The reason for one piece of the count, by its place in it, for all those allowed it.
		[[nodiscard]] const WorkStallReason& ofPiece(std::size_t index);
		/// The types of tool `colonist` hasn't got and couldn't get, each once, where that is all that keeps him from every piece
		/// of open work he is allowed; empty where he could do one, or something else keeps him from one. Of the pieces, and
		/// not the rows: a row's reason is the first of its pieces', and says nothing of the rest.
		[[nodiscard]] std::vector<std::string> onlyToolsMissingFor(EntityID colonist);

		[[nodiscard]] const Reads& reads() const { return readCount; }

	  private:
		/// How near a colonist is to doing a piece of work, the nearest last. What keeps it from moving is what holds up the
		/// one nearest to it. One yet to look may take it up at once, so nobody else's reason is given before his.
		enum class Standing : uint8_t { Unseen, NoTool, NoWay, NotReady, NoRoom, Able, YetToLook };
		/// The tool a cut takes, as ToolAccess has it, but that he could get one and has nowhere to put it.
		enum class HasTool : uint8_t { No, OthersGet, NoRoom, Yes };
		struct Colonist {
			EntityID			   entity = kInvalidEntity;
			const Memory*		   memory = nullptr;
			const SourceReachMemo* reach = nullptr;
			bool				   foundNoWork = false;
			/// He is out of work by a decision made with other rows forbidden than are now, or by none, so what he wasn't
			/// offered says nothing.
			bool yetToLook = false;
			/// What his last decision made of each goal it offered him.
			std::unordered_map<uint64_t, std::vector<const EvaluatedOption*>> options;
			/// How he stands to the tool a cut of each definition takes.
			std::unordered_map<uint32_t, HasTool> tools;
		};
		struct Sighting {
			Standing standing = Standing::Unseen;
			/// The tool he would need, while that is what he lacks.
			std::string tool;
		};

		[[nodiscard]] const std::vector<Colonist*>& allowedOn(assets::EntryHandle<assets::WorkRow> row);
		/// The reason of `row` from its pieces', each `judged` by its place in the count.
		template <typename Judge>
		[[nodiscard]] WorkStallReason				firstOf(assets::EntryHandle<assets::WorkRow> row, Judge&& judge) const;
		/// The reason of one piece, by its place in the count, as if the colony were only `colonist`.
		[[nodiscard]] WorkStallReason				reasonFor(std::size_t index, EntityID colonist);
		/// Why none of `who`, those allowed it, is on `work`.
		[[nodiscard]] WorkStallReason				reasonFor(const OpenWork& work, const std::vector<Colonist*>& who);
		[[nodiscard]] Sighting						sightingOf(Colonist& who, const OpenWork& work, const GoalTask& goal);
		[[nodiscard]] Standing						lastDecisionOn(const Colonist& who, const OpenWork& work, const GoalTask& goal, HasTool tool) const;
		[[nodiscard]] HasTool						toolFor(Colonist& who, uint32_t definition);

		World&												 world;
		ObtainableTools										 tools;
		const assets::EntryLibrary&							 library;
		const OpenWorkCount&								 count;
		std::vector<std::optional<WorkStallReason>>			 judged;
		std::unordered_map<EntityID, Colonist>				 colonists;
		std::unordered_map<uint32_t, std::vector<Colonist*>> allowed;
		Reads												 readCount;
	};

	/// An item, or a category as a whole, that a storage container is short of its minimum of, and what would keep it from
	/// coming.
	struct RefillWait {
		/// Of a category, the one the reason is about; 0 while there is none.
		uint32_t item = 0;
		/// The category whose minimum it is; None for an item's own.
		assets::ItemCategory category = assets::ItemCategory::None;
		/// How many beyond what is on its way; for its cut, beyond the known stock too.
		uint32_t units = 0;
		/// The goals, each with its item, any of which would bring some: with somebody offered one of these, nothing waits.
		std::vector<std::pair<uint64_t, uint32_t>> ways;
		/// None while no member knows of any to be had.
		std::optional<WorkStallReason> reason;
		/// Some colonist allowed the work that would bring it is out of work.
		bool someoneIdle = false;
	};
	/// By goal; of what a goal waits on, what the colony knows a source of first.
	using RefillWaits = std::unordered_map<uint64_t, std::vector<RefillWait>>;

	/// What the storage containers short of a minimum wait on, by the goal that would bring it: the container's own for goods
	/// lying loose, for goods in another container, and for goods nobody knows of; its cut for what is still short after
	/// those. A category short of its minimum is one wait, whichever of its items would do, and each cut that could make it up
	/// has its own. One with all of its minimums, or on their way, has none. One nobody can stand at has its own alone.
	/// Whether somebody is offered an item already isn't asked. Each shortage is judged as if the stock were for it alone. A
	/// minimum is what the player asked for; a rule without one takes what turns up, and waits on nothing.
	[[nodiscard]] RefillWaits refillWaits(World& world, const assets::EntryLibrary& library, const ClaimIndex& claims);

	/// The rows work or a need can fall under, by index. A row over others takes some itself only where they leave any over
	/// (Crafting, a recipe of a skill with no row); with none left over (Gathering, every kind of cut having its row) its
	/// own cell says nothing of who may do what is under it.
	[[nodiscard]] std::vector<bool> rowsTakingWork(const assets::EntryLibrary& library);

} // namespace ecs
