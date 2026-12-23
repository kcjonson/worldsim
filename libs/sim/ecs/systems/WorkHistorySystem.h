#pragma once

// WorkHistorySystem - what the player's work table says of the colony's work besides its settings: the hours put into each
// row over the last game day, when each colonist last did it, how much of it was open over the last days, and why open
// work isn't moving. It samples what every colonist is on once a game minute, and counts the open work (countOpenWork)
// every half a game hour; table() counts it afresh.
//
// Rows are named by index in the loaded config, so all of it is forgotten when that is replaced (setEntries).
//
// See /docs/design/game-systems/colonists/work-priorities.md (Row headings: demand and supply; Why a row isn't moving).

#include "../EntityID.h"
#include "../ISystem.h"
#include "../WorkRowStats.h"
#include "../components/WorkHistory.h"

#include <assets/Entries.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ecs {

	struct Task;

	/// Why a colonist with nothing to do has nothing to do.
	enum class NoWorkReason : uint8_t {
		NothingOpen,
		NothingAllowedWithinReach, // there is work, and none of it is both allowed him and within his reach
		UnderControl			   // the player has him, and has ordered nothing
	};

	/// The colony's side of the work table, as of one moment.
	struct WorkTable {
		struct Row {
			uint32_t open = 0;
			/// Colonist-hours over the last game day.
			float hoursDone = 0.0F;
			/// Colonists not forbidden all of it, and how many of those are idle: out of work (isIdle), not those the player has
			/// drafted.
			uint32_t allowed = 0;
			uint32_t idle = 0;
			/// Set once it has been open with nobody on it for kStalledAfterSeconds.
			WorkStallReason stalled;
			/// How much of it was open at each game hour, the oldest first, up to kOpenHistoryHours of them.
			std::vector<uint32_t> openByHour;
		};
		struct Colonist {
			EntityID entity = kInvalidEntity;
			/// Out of work (isIdle): his roster card nearly always reads "Wandering", and "Idle" is no sign of it.
			bool idle = false;
			/// Set while he is idle, and for one the player has drafted and left standing, who isn't.
			std::optional<NoWorkReason> noWork;
			/// The row he is on; none for a need outside the table, an order, or nothing.
			assets::EntryHandle<assets::WorkRow> row;
			/// Whether he is one of each row's `allowed`, by index.
			std::vector<bool> allowed;
			/// When he last did each row or one under it, by index, on the simulation clock.
			std::vector<std::optional<double>> lastDoneAt;
		};
		std::vector<Row>	  rows;
		std::vector<Colonist> colonists;
		/// Every piece of open work, whatever its row, and every idle colonist.
		uint32_t			 open = 0;
		uint32_t			 idle = 0;
		OpenWorkCount::Reads reads;
	};

	/// What keeps a colonist from a row's open work (WorkStalls::of).
	struct ColonistStall {
		EntityID		colonist = kInvalidEntity;
		WorkStallReason reason;
	};

	/// Priority 370: after the actions, so a sample is of what each colonist did with the frame.
	class WorkHistorySystem : public ISystem {
	  public:
		/// Game hours open work stands with nobody on it before its row says why.
		static constexpr double		 kStalledAfterSeconds = 2.0 * 3600.0;
		static constexpr std::size_t kHoursADay = 24;
		static constexpr std::size_t kOpenHistoryHours = 5 * kHoursADay;

		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 370; }
		[[nodiscard]] const char* name() const override { return "WorkHistory"; }

		/// The config whose rows these are, as it is wired. All that was kept is forgotten: it names rows of the one before.
		/// With none nothing is kept.
		void setEntries(const assets::EntryLibrary* library);

		/// The table now. It counts the open work, so it is for a screen that asks now and then, not for every frame.
		[[nodiscard]] WorkTable table();

		/// What keeps each colonist from the open work of `row` now, in the order table() has them. It counts the open work as
		/// table() does, so it is for when the player asks about one row.
		[[nodiscard]] std::vector<ColonistStall> stallsByColonist(assets::EntryHandle<assets::WorkRow> row);
		/// What keeps one colonist from the open work of each row now, by index, from one count.
		[[nodiscard]] std::vector<WorkStallReason> stallsOf(EntityID colonist);
		/// The types of tool that are all one colonist lacks now for the open work he is allowed
		/// (WorkStalls::onlyToolsMissingFor), from one count.
		[[nodiscard]] std::vector<std::string> onlyToolsMissingFor(EntityID colonist);
		/// What the storage containers short of a minimum wait on now, by goal (ecs::refillWaits). `claims` is as of now. It
		/// reads what the colony has in stock once some container is short, so it is for when a goal is found with nobody on it.
		[[nodiscard]] std::unordered_map<uint64_t, RefillWait> refillWaits(const ClaimIndex& claims) const;

	  private:
		using HourOfWork = std::vector<float>; // colonist-hours by row

		/// The row `task` is on, a row of these entries; none when its chain is none's or was picked under the ones before.
		[[nodiscard]] assets::EntryHandle<assets::WorkRow> rowOf(const Task& task) const;
		/// Credit each colonist's row with `hours`.
		void sample(float hours);
		/// Count the open work, and restart the wait of each row with none.
		void recount();
		void startHour(std::int64_t hour);
		/// Set `rows[index]` for a row and every row above it.
		template <typename Visit>
		void upward(assets::EntryHandle<assets::WorkRow> row, Visit&& visit) const;

		const assets::EntryLibrary* entries = nullptr;
		std::vector<bool>			takesWork;

		/// The game minute and hour last sampled, and the count's; none before the first.
		std::optional<std::int64_t> minuteSampled;
		std::optional<std::int64_t> hourSampled;

		/// The last day's hours, the one under way last.
		std::deque<HourOfWork>			  done;
		std::deque<std::vector<uint32_t>> openHours;
		/// How much was open at the last count, by row.
		std::vector<uint32_t> open;
		/// Since when each row has been open with nobody on it.
		std::vector<std::optional<double>> untouchedSince;
		/// The tasks under way as the entries were replaced, by instance: their rows are of the ones before.
		std::vector<uint64_t> tasksBefore;
	};

} // namespace ecs
