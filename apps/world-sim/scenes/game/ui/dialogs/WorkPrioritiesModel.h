#pragma once

// WorkPrioritiesModel - what the work table shows and what a press in it does, with no window. The settings are the
// sim's (ecs/WorkPriorities.h), and so is the colony's side of each row (ecs/systems/WorkHistorySystem.h); this holds how
// the player looks at them: Simple or Detailed, the rows folded away, what he searches and filters for, and the rows not
// worth listing.
//
// See /docs/design/game-systems/colonists/work-priorities.md.

#include <assets/Entries.h>
#include <ecs/EntityID.h>
#include <ecs/WorkRowNeeds.h>
#include <ecs/World.h>
#include <ecs/components/WorkPriorities.h>
#include <ecs/systems/ObtainableTools.h>
#include <ecs/systems/WorkHistorySystem.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace world_sim {

	class WorkPrioritiesModel {
	  public:
		using RowHandle = assets::EntryHandle<assets::WorkRow>;

		// Two views of one set of values: switching changes none of them.
		enum class Mode : uint8_t { Simple, Detailed };

		struct Column {
			ecs::EntityID id = 0; // a colonist, or ecs::kEveryone, which comes first
			std::string	  name;
			std::string	  heading; // his first name, and as much of the rest as tells him from another with it

			friend bool operator==(const Column&, const Column&) = default;
		};

		struct Row {
			RowHandle	handle;
			std::string id;
			std::string label;
			uint32_t	depth = 0;
			bool		hasRowsUnder = false; // that are listed
			bool		folded = false;

			friend bool operator==(const Row&, const Row&) = default;
		};

		enum class Mark : uint8_t { On, Off, Mixed, Level };

		struct Cell {
			Mark			   mark = Mark::On;
			int				   level = 0; // Level's, 1 to 9
			std::optional<int> skill;	  // none on a row with rows under it, for Everyone, and for work no skill is used in
			bool			   dimmed = false; // all the work takes a tool he hasn't got, nor could get

			friend bool operator==(const Cell&, const Cell&) = default;
		};

		// How much a row's status asks of the player: Quiet is the table working as set, Critical a mistake in it, and
		// CriticalUnder one in the rows under it, which the status names.
		enum class Tone : uint8_t { Quiet, Warning, Critical, CriticalUnder };

		// The colony's side of a row, to the precision it is shown at.
		struct Numbers {
			uint32_t open = 0;
			uint32_t doneTenths = 0; // tenths of a colonist-hour, over the last game day
			// The most that was open in each kTrendHours of the last five game days, oldest first, and then what is open now.
			std::vector<uint32_t> trend;
			uint32_t			  allowed = 0;
			uint32_t			  idle = 0;
			bool				  held = false; // it isn't moving
			std::string			  status;		// why, where that is known; empty while it moves
			Tone				  tone = Tone::Quiet;

			friend bool operator==(const Numbers&, const Numbers&) = default;
		};
		static constexpr std::size_t kTrendHours = 3;

		// One line of a hover: what it is of, a colonist or a fact, and what it says; with nothing said, `of` alone.
		struct HoverLine {
			std::string of;
			std::string says;

			friend bool operator==(const HoverLine&, const HoverLine&) = default;
		};
		struct Hover {
			std::string			   title;
			std::vector<HoverLine> lines;

			friend bool operator==(const Hover&, const Hover&) = default;
		};

		// What the player narrows the table to; none of it, nothing is left out.
		struct Filter {
			bool					   openWork = false; // rows with work open now
			// Rows where a colonist shown differs from the default, or, with none picked, what a newcomer starts with does.
			bool					   changed = false;
			std::vector<ecs::EntityID> colonists;		 // the columns shown, with Everyone's; none, every colonist's

			friend bool operator==(const Filter&, const Filter&) = default;
		};

		// `library` outlives the model.
		explicit WorkPrioritiesModel(const assets::EntryLibrary& library);

		// Reads the colonists again when the settings or who is in the colony changed. True when anything shown in the cells, or
		// which rows are listed, did, a fold or the mode included, since the last call. It reads the rows' numbers again too,
		// when they are due (readings()).
		bool refresh(ecs::World& world);
		// What changed the rows at the last refresh, if they did: work that turned up in the colony, a fold of the player's, or
		// what he looks for, opening the table included.
		enum class RowsBy : uint8_t { Work, Fold, Search };
		[[nodiscard]] RowsBy rowsBy() const { return shownBy; }
		// The table was opened: nothing is searched for or filtered, and the next refresh reads and reports everything, and
		// lists only the rows worth it then.
		void invalidate();

		[[nodiscard]] Mode					   mode() const { return shownMode; }
		[[nodiscard]] const std::vector<Column>& columns() const { return shownColumns; }
		// Everyone, and then each colonist, whoever is filtered out.
		[[nodiscard]] const std::vector<Column>& allColumns() const { return everyColumn; }
		// In the tree's order, without those under a folded row. Unless everything is shown, only: the top rows; one with work
		// open, or done in the last five game days; one somebody has set to something else than it began with; and the rows
		// above any of these. With a search or a filter of rows, those that pass all of them instead, whether they would be
		// listed or not, and the rows above them. A row once listed stays until the table is opened again or the player changes
		// what he looks for, so none goes from under the pointer.
		[[nodiscard]] const std::vector<Row>& rows() const { return shownRows; }
		[[nodiscard]] Cell					  cell(const ecs::World& world, ecs::EntityID column, RowHandle row) const;

		// How often the numbers have been read. They are when the table opens, when a setting or who is in the colony changes,
		// and otherwise once a game minute, as often as the sim samples them, but at most once a second of the player's.
		[[nodiscard]] uint32_t		 readings() const { return readingCount; }
		// Reads them again now, for what is asked of the world beside them to be of the same moment.
		void						 readNumbers(ecs::World& world);
		[[nodiscard]] const Numbers& numbers(RowHandle row) const { return shownNumbers[row.index]; }
		// How many are out of work, and who: in the colony, or of those allowed `row`.
		[[nodiscard]] uint32_t				   idle() const { return table.idle; }
		[[nodiscard]] std::vector<std::string> idleNames(std::optional<RowHandle> row = std::nullopt) const;
		// Each colonist and what keeps him from `row`, in the columns' order. It counts the open work, so it is for a hover.
		[[nodiscard]] std::vector<HoverLine> heldUp(ecs::World& world, RowHandle row) const;
		// One colonist and one row: when he last did it, the tool and the skill it takes, and, while it is held up, what keeps
		// him from it. Of a row with rows under it only the tool and the skill all of them take, and with what keeps him from it
		// the rows that does. For Everyone, what a newcomer starts with, where that isn't what the cell shows.
		[[nodiscard]] Hover cellHover(ecs::World& world, ecs::EntityID column, RowHandle row) const;
		// Why he is idle, or what he is doing. Nothing for Everyone.
		[[nodiscard]] Hover headHover(ecs::World& world, ecs::EntityID column) const;

		[[nodiscard]] bool showsAll() const { return everyRow; }
		void			   setShowsAll(bool all);

		// Rows with `text` in their label, at any depth, whatever the case and however many spaces. The path to each is open, as
		// it is to what a filter of rows finds, and the player's own folds are as they were once he looks for neither.
		void setSearch(std::string_view text);

		[[nodiscard]] const Filter& filter() const { return filtered; }
		void						setFilter(const ecs::World& world, Filter wanted);
		// What is filtered for, in a few words; empty for nothing.
		[[nodiscard]] std::string filterText() const;

		void setMode(Mode mode);
		void toggleFold(RowHandle row);

		// A click in Simple mode: on turns off, off turns on, mixed turns on.
		void toggle(ecs::World& world, ecs::EntityID column, RowHandle row) const;
		// Detailed mode's: 1 to 9, or none to forbid.
		void setLevel(ecs::World& world, ecs::EntityID column, RowHandle row, std::optional<int> level) const;

		// Where a colonist's column can be copied to: each other colonist, then Everyone.
		[[nodiscard]] std::vector<Column> copyTargets(ecs::EntityID from) const;
		void							  copy(ecs::World& world, ecs::EntityID from, ecs::EntityID to) const;

	  private:
		// A cell's mark: `setting`, or with none, of settings that differ, `allAllowed` being that none of them forbids.
		[[nodiscard]] Cell markedAs(const std::optional<ecs::WorkPrioritySetting>& setting, bool allAllowed) const;
		// What `column` itself holds of `row` and the rows under it: for Everyone, what a newcomer starts with.
		[[nodiscard]] Cell ownCell(const ecs::World& world, ecs::EntityID column, RowHandle row) const;
		[[nodiscard]] Hover everyonesHover(const ecs::World& world, RowHandle row) const;
		// No row of the branch is forbidden in `column`.
		[[nodiscard]] bool allAllowed(const ecs::World& world, ecs::EntityID column, RowHandle row) const;
		void			   readColumns(ecs::World& world);
		// Of every colonist the columns shown, and what of the settings the rows are listed by.
		void			   narrowColumns(const ecs::World& world);
		void readTools(ecs::World& world);
		[[nodiscard]] const ecs::WorkTable::Colonist* readingOf(ecs::EntityID colonist) const;
		[[nodiscard]] bool numbersDue(ecs::World& world) const;
		// Why `row` isn't moving, in the player's words, for a table just read.
		[[nodiscard]] std::string statusOf(RowHandle row) const;
		// The lowest rows under `row` that `isOne` holds for, by index, as a status names them. With none it is work of the
		// row's own, which no row under it takes.
		template <typename IsOne>
		[[nodiscard]] std::string namesUnder(RowHandle row, IsOne&& isOne) const;
		// What keeps one colonist from `row` now, in a hover's words; empty when nothing does, or he could do some of it while
		// another part is what holds it up.
		[[nodiscard]] std::string whyNot(ecs::World& world, ecs::EntityID colonist, RowHandle row, bool allowedSome) const;
		// He looks for some rows among them all.
		[[nodiscard]] bool looksForRows() const { return !searched.empty() || filtered.openWork || filtered.changed; }
		[[nodiscard]] bool isWanted(uint32_t row) const;
		// Lists what is wanted besides what is listed already.
		void listRows();
		// What the player looks for changed, so only what is wanted now is listed.
		void relist();
		void showRows();
		// The folds in force: the player's, or those he makes in what he looks for.
		[[nodiscard]] std::vector<bool>&	   folds() { return looksForRows() ? foldedWhileLooking : folded; }

		const assets::EntryLibrary& library;
		std::vector<ecs::WorkRowNeeds>		  needs;  // by row index, as all of these
		std::vector<bool>					  folded; // a fold under a folded row kept
		std::vector<bool>					  foldedWhileLooking;
		std::string							  searched; // in lower case
		Filter								  filtered;
		bool								  everyRow = false;
		std::vector<bool>					  listed;
		std::vector<bool>					  set;	   // somebody's setting isn't what it began as
		std::vector<bool>					  changed; // as Filter::changed has it
		std::vector<bool>					  doneLately;
		ecs::WorkTable						  table;
		std::vector<Numbers>				  shownNumbers; // by row index
		uint32_t							  readingCount = 0;
		std::optional<double>				  readAt; // on the simulation clock
		Mode								  shownMode = Mode::Simple;
		bool								  viewChanged = true;
		RowsBy								  shownBy = RowsBy::Search;
		RowsBy								  changedBy = RowsBy::Search; // since the last refresh
		std::optional<uint64_t>				  readRevision;
		std::vector<Column>					  everyColumn;
		std::vector<Column>					  shownColumns;
		// As of the last reading, by colonist and then by type, for each type some row's work takes.
		std::map<ecs::EntityID, std::map<std::string, ecs::ToolAccess>> tools;
		std::vector<Row>					  shownRows;
	};

} // namespace world_sim
