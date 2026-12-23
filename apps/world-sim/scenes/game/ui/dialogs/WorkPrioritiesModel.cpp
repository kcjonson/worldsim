#include "WorkPrioritiesModel.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"

#include <ecs/ChainEntries.h>
#include <ecs/ColonyMembership.h>
#include <ecs/ThoughtTypes.h>
#include <ecs/WorkPriorities.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Skills.h>
#include <ecs/systems/TimeSystem.h>

#include <assets/AssetRegistry.h>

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

		// By name: the ids they come in the order of follow the order the assets loaded in.
		std::string missingNames(const std::vector<ecs::MissingForWork>& missing) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			std::vector<std::string>	 names;
			for (const ecs::MissingForWork& each : missing) {
				names.push_back(each.item != 0 ? registry.labelOf(registry.getDefName(each.item)) : each.tool);
			}
			std::ranges::sort(names);
			std::string listed;
			for (const std::string& name : names) {
				listed += (listed.empty() ? "" : ", ") + name;
			}
			return listed;
		}

		// What isn't ready yet waits on another row, or on time, and that row is the one to look at.
		WorkPrioritiesModel::Tone toneOf(const ecs::WorkTable::Row& row) {
			using Tone = WorkPrioritiesModel::Tone;
			switch (row.stalled.stall) {
				case ecs::WorkStall::None:
				case ecs::WorkStall::YetToLook:
				case ecs::WorkStall::NotReady:
				case ecs::WorkStall::EveryoneBusy: break;
				case ecs::WorkStall::NobodyAllowed: return row.allowed > 0 ? Tone::CriticalUnder : Tone::Critical;
				case ecs::WorkStall::Missing:
				case ecs::WorkStall::NoRoom:
				case ecs::WorkStall::Unseen:
				case ecs::WorkStall::Unreachable: return Tone::Warning;
			}
			return Tone::Quiet;
		}

		// Of one colonist; who could do it is on something else, as his card says.
		std::string reasonOf(ecs::World& world, const ecs::ColonistStall& his) {
			switch (his.reason.stall) {
				case ecs::WorkStall::NobodyAllowed: return "Not allowed";
				case ecs::WorkStall::YetToLook: return "Hasn't looked yet";
				case ecs::WorkStall::Missing:
					return (his.reason.missing.front().item == 0 ? "Has no " : "Missing ") + missingNames(his.reason.missing);
				case ecs::WorkStall::NotReady: return "Not ready yet";
				case ecs::WorkStall::NoRoom: return "No room";
				case ecs::WorkStall::Unseen: return "Hasn't seen it";
				case ecs::WorkStall::Unreachable: return "Can't reach it";
				case ecs::WorkStall::None:
				case ecs::WorkStall::EveryoneBusy: break;
			}
			std::string doing = adapters::getColonistActivity(world, his.colonist).label;
			if (!doing.empty()) {
				return doing;
			}
			return world.hasComponent<ecs::PlayerControlled>(his.colonist) ? "Drafted" : "Idle";
		}

		// By the end, so the last is what is open now. None when nothing was open in all that time.
		std::vector<uint32_t> trendOf(const ecs::WorkTable::Row& row) {
			std::vector<uint32_t> trend{row.open};
			for (std::size_t end = row.openByHour.size(); end > 0;) {
				const std::size_t begin = end - std::min(end, WorkPrioritiesModel::kTrendHours);
				trend.push_back(*std::max_element(
					row.openByHour.begin() + static_cast<std::ptrdiff_t>(begin), row.openByHour.begin() + static_cast<std::ptrdiff_t>(end)
				));
				end = begin;
			}
			if (std::ranges::max(trend) == 0) {
				return {};
			}
			std::ranges::reverse(trend);
			return trend;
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
		  folded(library.workRows.size(), false),
		  listed(library.workRows.size(), false),
		  set(library.workRows.size(), false),
		  doneLately(library.workRows.size(), false),
		  shownNumbers(library.workRows.size()) {}

	void WorkPrioritiesModel::invalidate() {
		readRevision.reset();
		readAt.reset();
		listed.assign(listed.size(), false);
	}

	bool WorkPrioritiesModel::refresh(ecs::World& world) {
		const uint64_t revision = ecs::workPrioritiesRevision(world);
		if (readRevision != revision) {
			// Those left may agree where one who has gone did not.
			settle(world, ecs::kEveryone);
			readRevision = ecs::workPrioritiesRevision(world);
			viewChanged = true;
			readColumns(world);
			readNumbers(world);
		} else if (numbersDue(world)) {
			readNumbers(world);
		}
		return std::exchange(viewChanged, false);
	}

	bool WorkPrioritiesModel::numbersDue(ecs::World& world) const {
		const double speed = world.getSystem<ecs::TimeSystem>().speedScale();
		return !readAt.has_value() || ecs::simulationSeconds(world) - *readAt >= ecs::kSimulationSecondsPerGameMinute * std::max(1.0, speed);
	}

	void WorkPrioritiesModel::readNumbers(ecs::World& world) {
		constexpr double kLately = static_cast<double>(ecs::WorkHistorySystem::kOpenHistoryHours) * ecs::kSimulationSecondsPerGameHour;
		const double	 now = ecs::simulationSeconds(world);
		table = world.getSystem<ecs::WorkHistorySystem>().table();
		readAt = now;
		++readingCount;
		for (std::size_t index = 0; index < table.rows.size(); ++index) {
			const ecs::WorkTable::Row& row = table.rows[index];
			shownNumbers[index] = {
				.open = row.open,
				.doneTenths = static_cast<uint32_t>(std::lround(row.hoursDone * 10.0F)),
				.trend = trendOf(row),
				.allowed = row.allowed,
				.idle = row.idle,
				.held = row.stalled.stall != ecs::WorkStall::None,
				.status = statusOf({static_cast<uint32_t>(index)}),
				.tone = toneOf(row),
			};
			doneLately[index] = row.hoursDone > 0.0F || std::ranges::any_of(table.colonists, [&](const ecs::WorkTable::Colonist& each) {
				return each.lastDoneAt[index].has_value() && now - *each.lastDoneAt[index] < kLately;
			});
		}
		listRows();
	}

	std::string WorkPrioritiesModel::statusOf(RowHandle row) const {
		const ecs::WorkTable::Row& read = table.rows[row.index];
		switch (read.stalled.stall) {
			case ecs::WorkStall::None:
			case ecs::WorkStall::YetToLook: break;
			case ecs::WorkStall::NobodyAllowed: {
				if (read.allowed == 0) {
					return "Nobody allowed";
				}
				std::string names;
				for (const RowHandle under : forbiddenUnder(row)) {
					names += (names.empty() ? "" : ", ") + library.workRows[under.index].label;
				}
				// With none, it is work of the row's own, which no row under it takes.
				return (names.empty() ? "Other work" : names) + ": not allowed";
			}
			case ecs::WorkStall::Missing: return "Missing " + missingNames(read.stalled.missing);
			case ecs::WorkStall::NotReady: return "Not ready yet";
			case ecs::WorkStall::NoRoom: return "No room";
			case ecs::WorkStall::Unseen: return "Nobody allowed has seen it";
			case ecs::WorkStall::Unreachable: return "Nobody can reach it";
			case ecs::WorkStall::EveryoneBusy: return read.idle > 0 ? "Those who could are busy" : "Everyone's busy";
		}
		return {};
	}

	std::vector<RowHandle> WorkPrioritiesModel::forbiddenUnder(RowHandle row) const {
		const auto forbidden = [this](std::size_t index) { return table.rows[index].open > 0 && table.rows[index].allowed == 0; };
		std::vector<RowHandle> lowest;
		for (uint32_t index = row.index + 1; index < library.workRows[row.index].branchEnd; ++index) {
			bool under = false;
			for (uint32_t below = index + 1; below < library.workRows[index].branchEnd; ++below) {
				under = under || forbidden(below);
			}
			if (forbidden(index) && !under) {
				lowest.push_back({index});
			}
		}
		return lowest;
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
		for (uint32_t index = 0; index < set.size(); ++index) {
			set[index] = std::ranges::any_of(shownColumns, [&](const Column& column) {
				return ecs::workPriorityOf(world, column.id, {index}).setting != ecs::workPriorityOn();
			});
		}
	}

	void WorkPrioritiesModel::listRows() {
		for (uint32_t index = 0; index < listed.size(); ++index) {
			if (library.workRows[index].depth == 0 || everyRow || set[index] || doneLately[index] || shownNumbers[index].open > 0) {
				for (RowHandle row{index}; row.valid() && !listed[row.index]; row = library.workRows[row.index].parent) {
					listed[row.index] = true;
				}
			}
		}
		showRows();
	}

	void WorkPrioritiesModel::showRows() {
		const std::vector<Row> before = std::exchange(shownRows, {});
		for (uint32_t index = 0; index < library.workRows.size();) {
			const assets::WorkRow& row = library.workRows[index];
			if (!listed[index]) { // and so nothing under it
				index = row.branchEnd;
				continue;
			}
			shownRows.push_back(
				{.handle = {index},
				 .id = row.id,
				 .label = row.label,
				 .depth = row.depth,
				 .hasRowsUnder = std::find(listed.begin() + index + 1, listed.begin() + row.branchEnd, true) != listed.begin() + row.branchEnd,
				 .folded = folded[index]}
			);
			index = folded[index] ? row.branchEnd : index + 1;
		}
		viewChanged = viewChanged || shownRows != before;
	}

	std::vector<std::string> WorkPrioritiesModel::idleNames(std::optional<RowHandle> row) const {
		std::vector<std::string> names;
		for (const Column& column : shownColumns) {
			const auto his = std::ranges::find(table.colonists, column.id, &ecs::WorkTable::Colonist::entity);
			if (his != table.colonists.end() && his->idle && (!row.has_value() || his->allowed[row->index])) {
				names.push_back(column.name);
			}
		}
		return names;
	}

	std::vector<WorkPrioritiesModel::HeldUp> WorkPrioritiesModel::heldUp(ecs::World& world, RowHandle row) const {
		const std::vector<ecs::ColonistStall> stalls = world.getSystem<ecs::WorkHistorySystem>().stallsByColonist(row);
		std::vector<HeldUp>					  each;
		for (const Column& column : shownColumns) {
			if (const auto his = std::ranges::find(stalls, column.id, &ecs::ColonistStall::colonist); his != stalls.end()) {
				each.push_back({.name = column.name, .reason = reasonOf(world, *his)});
			}
		}
		return each;
	}

	void WorkPrioritiesModel::setShowsAll(bool all) {
		if (everyRow != all) {
			everyRow = all;
			listed.assign(listed.size(), false);
			listRows();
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
