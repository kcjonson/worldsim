#pragma once

// WorkPrioritiesModel - what the work table shows and what a press in it does, with no window. The settings are the
// sim's (ecs/WorkPriorities.h); this holds how the player looks at them: Simple or Detailed, and the rows folded away.
//
// See /docs/design/game-systems/colonists/work-priorities.md.

#include <assets/Entries.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <ecs/components/WorkPriorities.h>

#include <cstdint>
#include <optional>
#include <string>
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
			bool		hasRowsUnder = false;
			bool		folded = false;
		};

		enum class Mark : uint8_t { On, Off, Mixed, Level };

		struct Cell {
			Mark			   mark = Mark::On;
			int				   level = 0; // Level's, 1 to 9
			std::optional<int> skill;	  // none on a row with rows under it, for Everyone, and for work no skill is used in

			friend bool operator==(const Cell&, const Cell&) = default;
		};

		// `library` outlives the model.
		explicit WorkPrioritiesModel(const assets::EntryLibrary& library);

		// Reads the colonists again when the settings or who is in the colony changed, and settles them. True when anything
		// shown did, a fold or the mode included, since the last call.
		bool refresh(ecs::World& world);
		// The next refresh reads and reports everything: the table was opened.
		void invalidate() { readRevision.reset(); }

		[[nodiscard]] Mode					   mode() const { return shownMode; }
		[[nodiscard]] const std::vector<Column>& columns() const { return shownColumns; }
		// In the tree's order, without those under a folded row.
		[[nodiscard]] const std::vector<Row>& rows() const { return shownRows; }
		[[nodiscard]] Cell					  cell(const ecs::World& world, ecs::EntityID column, RowHandle row) const;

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
		using Settings = std::vector<ecs::WorkPrioritySetting>; // a column's, by row index

		// No row of the branch is forbidden, to him or, for Everyone, to any colonist (to a newcomer, with none).
		[[nodiscard]] bool	   allAllowed(const ecs::World& world, ecs::EntityID column, RowHandle row) const;
		[[nodiscard]] Settings settingsOf(const ecs::World& world, ecs::EntityID column) const;
		// Makes every row of a column come to what `wanted` says.
		void write(ecs::World& world, ecs::EntityID column, const Settings& wanted) const;
		// A parent whose rows under it agree is set as they are, the deepest first.
		void matchParentsToRows(Settings& settings) const;
		// After a change to `column` (Everyone's for a change to who is in the colony), so what is stored is what is shown:
		// its parents match the rows under them, and Everyone's own column, which a newcomer starts from, takes each row the
		// colonists agree on.
		void			   settle(ecs::World& world, ecs::EntityID column) const;
		void			   readColumns(ecs::World& world);
		void			   showRows();

		const assets::EntryLibrary& library;
		// By row index: the skills the work of a row with none under it is scored with.
		std::vector<std::vector<std::string>> rowSkills;
		std::vector<bool>					  folded; // by row index, a fold under a folded row kept
		Mode								  shownMode = Mode::Simple;
		bool								  viewChanged = true;
		std::optional<uint64_t>				  readRevision;
		std::vector<Column>					  shownColumns;
		std::vector<Row>					  shownRows;
	};

} // namespace world_sim
