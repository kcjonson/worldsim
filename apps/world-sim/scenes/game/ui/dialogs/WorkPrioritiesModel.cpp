#include "WorkPrioritiesModel.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"

#include <ecs/ChainEntries.h>
#include <ecs/ColonyMembership.h>
#include <ecs/ThoughtTypes.h>
#include <ecs/WorkPriorities.h>
#include <ecs/components/Skills.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

namespace world_sim {

	namespace {

		using RowHandle = WorkPrioritiesModel::RowHandle;

		// The skill the decision scores a work entry's tasks with: its own, else its acting action's work rate, else that
		// action's. Empty for work no skill is used in.
		std::string skillOf(const assets::EntryLibrary& library, const assets::WorkEntry& work) {
			if (!work.skill.empty()) {
				return work.skill;
			}
			const std::optional<ecs::ActingStep> acting = ecs::actingStepOf(library, work.chain.handle);
			if (!acting.has_value()) {
				return {};
			}
			const assets::ActionEntry& action = library.actions[acting->action.index];
			for (const assets::EffectRow& effect : action.effects) {
				if (const auto* worked = std::get_if<assets::WorkEffect>(&effect)) {
					return worked->rate;
				}
			}
			return action.skill;
		}

		bool hasRowsUnder(const assets::EntryLibrary& library, uint32_t index) {
			return library.workRows[index].branchEnd > index + 1;
		}

		std::vector<std::vector<std::string>> skillsByRow(const assets::EntryLibrary& library) {
			std::vector<std::vector<std::string>> skills(library.workRows.size());
			for (const assets::WorkEntry& work : library.work) {
				const std::string skill = skillOf(library, work);
				if (skill.empty()) {
					continue;
				}
				const auto add = [&](RowHandle row) {
					if (hasRowsUnder(library, row.index)) {
						return;
					}
					if (std::vector<std::string>& known = skills[row.index]; std::ranges::find(known, skill) == known.end()) {
						known.push_back(skill);
					}
				};
				add(work.category.handle);
				for (const assets::WorkRowMatch& match : work.rowMatches) {
					add(match.row);
				}
			}
			return skills;
		}

		// The one setting `all` have. On, for some that are all on at different numbers under an `own` that is off; with
		// no agreement, `own`.
		ecs::WorkPrioritySetting agreedOr(const ecs::WorkPrioritySetting& own, std::span<const ecs::WorkPrioritySetting> all) {
			if (std::ranges::all_of(all, [&](const ecs::WorkPrioritySetting& each) { return each == all.front(); })) {
				return all.empty() ? own : all.front();
			}
			return own.forbidden && std::ranges::none_of(all, &ecs::WorkPrioritySetting::forbidden) ? ecs::workPriorityOn() : own;
		}

		std::string_view restOfName(std::string_view name) {
			const std::size_t space = name.find(' ');
			return space == std::string_view::npos ? std::string_view{} : name.substr(space + 1);
		}

		// Ada Lovelace beside Ada Lee and Ada Byron: "Ada Lo", "Ada Le" and "Ada B". Two with the whole name the same keep
		// "Ada".
		void tellApart(std::vector<WorkPrioritiesModel::Column>& columns) {
			using Column = WorkPrioritiesModel::Column;
			std::vector<std::string> headings;
			for (const Column& column : columns) {
				const std::string_view rest = restOfName(column.name);
				std::size_t			   length = 0;
				for (const Column& other : columns) {
					if (other.heading != column.heading || other.name == column.name) {
						continue;
					}
					const std::string_view others = restOfName(other.name);
					while (length < rest.size() && ecs::shortenSubjectName(rest, length) == ecs::shortenSubjectName(others, length)) {
						++length;
					}
				}
				headings.push_back(length == 0 ? column.heading : column.heading + " " + ecs::shortenSubjectName(rest, length));
			}
			for (std::size_t index = 0; index < columns.size(); ++index) {
				columns[index].heading = std::move(headings[index]);
			}
		}

	} // namespace

	WorkPrioritiesModel::WorkPrioritiesModel(const assets::EntryLibrary& library)
		: library(library),
		  rowSkills(skillsByRow(library)),
		  folded(library.workRows.size(), false) {
		showRows();
	}

	bool WorkPrioritiesModel::refresh(ecs::World& world) {
		const uint64_t revision = ecs::workPrioritiesRevision(world);
		if (readRevision == revision) {
			return std::exchange(viewChanged, false);
		}
		// Those left may agree where one who has gone did not.
		settle(world, ecs::kEveryone);
		readRevision = ecs::workPrioritiesRevision(world);
		viewChanged = false;
		readColumns(world);
		return true;
	}

	void WorkPrioritiesModel::readColumns(ecs::World& world) {
		const std::vector<Column> before = std::exchange(shownColumns, {{.id = ecs::kEveryone, .name = "Everyone", .heading = "Everyone"}});
		for (adapters::ColonistData& colonist : adapters::getColonists(world)) {
			std::string heading = adapters::firstNameOf(colonist.name);
			shownColumns.push_back({.id = colonist.id, .name = std::move(colonist.name), .heading = std::move(heading)});
		}
		// The world's order changes as a colonist goes; those who stay keep theirs, and a newcomer goes last.
		std::ranges::stable_sort(shownColumns, {}, [&before](const Column& column) {
			return std::ranges::find(before, column.id, &Column::id) - before.begin();
		});
		tellApart(shownColumns);
	}

	void WorkPrioritiesModel::showRows() {
		shownRows.clear();
		for (uint32_t index = 0; index < library.workRows.size();) {
			const assets::WorkRow& row = library.workRows[index];
			shownRows.push_back(
				{.handle = {index},
				 .id = row.id,
				 .label = row.label,
				 .depth = row.depth,
				 .hasRowsUnder = hasRowsUnder(library, index),
				 .folded = folded[index]}
			);
			index = folded[index] ? row.branchEnd : index + 1;
		}
	}

	WorkPrioritiesModel::Cell WorkPrioritiesModel::cell(const ecs::World& world, ecs::EntityID column, RowHandle row) const {
		const std::span<const assets::WorkRow> all = library.workRows;
		Cell								   shown;

		// What the cell stands for: one setting, or none where what is under it, or the colonists, differ.
		std::optional<ecs::WorkPrioritySetting> setting;
		if (column == ecs::kEveryone) {
			setting = ecs::sharedWorkPriority(world, all, row);
		} else if (!ecs::branchIsMixed(world, all, column, row)) {
			setting = ecs::workPriorityOf(world, column, row).setting;
		}

		if (setting.has_value() && setting->forbidden) {
			shown.mark = Mark::Off;
		} else if (shownMode == Mode::Simple) {
			// Settings that differ only in their number are all on here.
			shown.mark = setting.has_value() || allAllowed(world, column, row) ? Mark::On : Mark::Mixed;
		} else if (setting.has_value()) {
			shown.mark = Mark::Level;
			shown.level = *ecs::workLevelOf(*setting);
		} else {
			shown.mark = Mark::Mixed;
		}

		if (column != ecs::kEveryone && !rowSkills[row.index].empty()) {
			const auto* skills = world.getComponent<ecs::Skills>(column);
			float		best = 0.0F;
			for (const std::string& skill : rowSkills[row.index]) {
				best = std::max(best, skills != nullptr ? skills->getLevel(skill) : 0.0F);
			}
			shown.skill = static_cast<int>(std::floor(best));
		}
		return shown;
	}

	bool WorkPrioritiesModel::allAllowed(const ecs::World& world, ecs::EntityID column, RowHandle row) const {
		const auto allowed = [&](ecs::EntityID colonist) {
			for (uint32_t index = row.index; index < library.workRows[row.index].branchEnd; ++index) {
				if (ecs::workPriorityOf(world, colonist, {index}).setting.forbidden) {
					return false;
				}
			}
			return true;
		};
		if (column != ecs::kEveryone || shownColumns.size() == 1) {
			return allowed(column);
		}
		return std::ranges::all_of(shownColumns, [&](const Column& each) { return each.id == ecs::kEveryone || allowed(each.id); });
	}

	void WorkPrioritiesModel::setMode(Mode mode) {
		if (shownMode != mode) {
			shownMode = mode;
			viewChanged = true;
		}
	}

	void WorkPrioritiesModel::toggleFold(RowHandle row) {
		folded[row.index] = !folded[row.index];
		viewChanged = true;
		showRows();
	}

	WorkPrioritiesModel::Settings WorkPrioritiesModel::settingsOf(const ecs::World& world, ecs::EntityID column) const {
		Settings settings;
		for (uint32_t index = 0; index < library.workRows.size(); ++index) {
			settings.push_back(ecs::workPriorityOf(world, column, {index}).setting);
		}
		return settings;
	}

	// A row stands before those under it, so setting it and then them leaves each as wanted.
	void WorkPrioritiesModel::write(ecs::World& world, ecs::EntityID column, const Settings& wanted) const {
		for (uint32_t index = 0; index < wanted.size(); ++index) {
			if (ecs::workPriorityOf(world, column, {index}).setting != wanted[index]) {
				ecs::setWorkPriority(world, library.workRows, column, {index}, wanted[index]);
			}
		}
	}

	void WorkPrioritiesModel::matchParentsToRows(Settings& settings) const {
		for (uint32_t index = static_cast<uint32_t>(settings.size()); index-- > 0;) {
			const std::span<const ecs::WorkPrioritySetting> all = settings;
			settings[index] = agreedOr(all[index], all.subspan(index + 1, library.workRows[index].branchEnd - index - 1));
		}
	}

	void WorkPrioritiesModel::settle(ecs::World& world, ecs::EntityID column) const {
		std::vector<ecs::EntityID> colonists;
		world.visitEach<ecs::ColonyMember>([&](ecs::EntityID entity, const ecs::ColonyMember&) {
			colonists.push_back(entity);
			return true;
		});
		std::vector<Settings> theirs;
		for (const ecs::EntityID colonist : colonists) {
			theirs.push_back(settingsOf(world, colonist));
			if (column == ecs::kEveryone || column == colonist) {
				matchParentsToRows(theirs.back());
			}
		}
		Settings everyones = settingsOf(world, ecs::kEveryone);
		for (std::size_t row = 0; row < everyones.size(); ++row) {
			Settings each;
			for (const Settings& his : theirs) {
				each.push_back(his[row]);
			}
			everyones[row] = agreedOr(everyones[row], each);
		}
		matchParentsToRows(everyones);
		// Everyone's first: a write to it is made to every colonist too, and theirs then go back.
		write(world, ecs::kEveryone, everyones);
		for (std::size_t index = 0; index < colonists.size(); ++index) {
			write(world, colonists[index], theirs[index]);
		}
	}

	void WorkPrioritiesModel::toggle(ecs::World& world, ecs::EntityID column, RowHandle row) const {
		const bool on = cell(world, column, row).mark == Mark::On;
		ecs::setWorkPriority(world, library.workRows, column, row, on ? ecs::kWorkForbidden : ecs::workPriorityOn());
		settle(world, column);
	}

	void WorkPrioritiesModel::setLevel(ecs::World& world, ecs::EntityID column, RowHandle row, std::optional<int> level) const {
		ecs::setWorkPriority(world, library.workRows, column, row, level.has_value() ? ecs::workPriorityAt(*level) : ecs::kWorkForbidden);
		settle(world, column);
	}

	std::vector<WorkPrioritiesModel::Column> WorkPrioritiesModel::copyTargets(ecs::EntityID from) const {
		std::vector<Column> targets;
		for (const Column& column : shownColumns) {
			if (column.id != from && column.id != ecs::kEveryone) {
				targets.push_back(column);
			}
		}
		targets.push_back(shownColumns.front());
		return targets;
	}

	void WorkPrioritiesModel::copy(ecs::World& world, ecs::EntityID from, ecs::EntityID to) const {
		ecs::copyWorkPriorities(world, from, to);
		settle(world, to);
	}

} // namespace world_sim
