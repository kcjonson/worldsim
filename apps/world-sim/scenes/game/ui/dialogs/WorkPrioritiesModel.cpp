#include "WorkPrioritiesModel.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"

#include <ecs/ThoughtTypes.h>
#include <ecs/WorkPriorities.h>
#include <ecs/components/Memory.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Skills.h>
#include <ecs/systems/TimeSystem.h>

#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>

namespace world_sim {

	namespace {

		using RowHandle = WorkPrioritiesModel::RowHandle;

		bool hasRowsUnder(const assets::EntryLibrary& library, uint32_t index) {
			return library.workRows[index].branchEnd > index + 1;
		}

		// An empty name is work that needs none.
		bool allNeedOne(const std::vector<std::string>& names) {
			return !names.empty() && std::ranges::find(names, std::string{}) == names.end();
		}

		int skillLevel(const ecs::World& world, ecs::EntityID colonist, const std::string& skill) {
			const auto* skills = world.getComponent<ecs::Skills>(colonist);
			return skills != nullptr ? static_cast<int>(std::floor(skills->getLevel(skill))) : 0;
		}

		std::string lowerCase(std::string_view text) {
			std::string lower(text);
			std::ranges::transform(lower, lower.begin(), [](unsigned char each) { return static_cast<char>(std::tolower(each)); });
			return lower;
		}

		std::string agoText(double seconds) {
			const auto count = [&](double unit, const char* name) {
				const auto many = static_cast<int64_t>(seconds / unit);
				return std::to_string(many) + " " + name + (many == 1 ? " ago" : "s ago");
			};
			if (seconds < ecs::kSimulationSecondsPerGameMinute) {
				return "Just now";
			}
			return seconds < ecs::kSimulationSecondsPerGameHour	 ? count(ecs::kSimulationSecondsPerGameMinute, "minute")
				   : seconds < ecs::kSimulationSecondsPerGameDay ? count(ecs::kSimulationSecondsPerGameHour, "hour")
																 : count(ecs::kSimulationSecondsPerGameDay, "day");
		}

		// As the reasons a row isn't moving have it: one that others are getting each there is of is none he has.
		bool hasNone(ecs::ToolAccess access) {
			return access == ecs::ToolAccess::None || access == ecs::ToolAccess::OthersGet;
		}

		std::string joined(const std::vector<std::string>& names) {
			std::string listed;
			for (const std::string& name : names) {
				listed += (listed.empty() ? "" : ", ") + name;
			}
			return listed;
		}

		// By name: the ids they come in the order of follow the order the assets loaded in.
		std::string missingNames(const std::vector<ecs::MissingForWork>& missing) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			std::vector<std::string>	 names;
			for (const ecs::MissingForWork& each : missing) {
				names.push_back(
					each.item != 0		  ? registry.labelOf(registry.getDefName(each.item))
					: !each.group.empty() ? assets::RecipeRegistry::labelOf(assets::RecipeInput{.group = each.group})
										  : each.tool
				);
			}
			std::ranges::sort(names);
			const auto repeats = std::ranges::unique(names);
			names.erase(repeats.begin(), repeats.end());
			return joined(names);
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

		// As his card says; the player's own, while he has given him nothing to do. Empty for one who does nothing.
		std::string doingOf(ecs::World& world, ecs::EntityID colonist) {
			std::string doing = adapters::getColonistActivity(world, colonist).label;
			if (!doing.empty()) {
				return doing;
			}
			return world.hasComponent<ecs::PlayerControlled>(colonist) ? "Drafted" : "";
		}

		// Of one colonist; who could do it is on something else, or, with nothing said, at nothing.
		std::string reasonOf(ecs::World& world, ecs::EntityID colonist, const ecs::WorkStallReason& reason) {
			switch (reason.stall) {
				case ecs::WorkStall::NobodyAllowed: return "Not allowed";
				case ecs::WorkStall::YetToLook: return "Hasn't looked yet";
				case ecs::WorkStall::Missing:
					return (!reason.missing.front().tool.empty() ? "Has no " : "Missing ") + missingNames(reason.missing);
				case ecs::WorkStall::NotReady: return "Not ready yet";
				case ecs::WorkStall::NoRoom: return "No room";
				case ecs::WorkStall::Unseen: return "Hasn't seen it";
				case ecs::WorkStall::Unreachable: return "Can't reach it";
				case ecs::WorkStall::None:
				case ecs::WorkStall::EveryoneBusy: break;
			}
			return doingOf(world, colonist);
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
		  needs(ecs::workRowNeeds(library)),
		  folded(library.workRows.size(), false),
		  foldedWhileLooking(library.workRows.size(), false),
		  listed(library.workRows.size(), false),
		  set(library.workRows.size(), false),
		  changed(library.workRows.size(), false),
		  doneLately(library.workRows.size(), false),
		  shownNumbers(library.workRows.size()) {}

	void WorkPrioritiesModel::invalidate() {
		readRevision.reset();
		readAt.reset();
		changedBy = RowsBy::Search;
		searched.clear();
		filtered = {};
		listed.assign(listed.size(), false);
	}

	bool WorkPrioritiesModel::refresh(ecs::World& world) {
		const uint64_t revision = ecs::workPrioritiesRevision(world);
		if (readRevision != revision) {
			readRevision = revision;
			viewChanged = true;
			readColumns(world);
			readNumbers(world);
		} else if (numbersDue(world)) {
			readNumbers(world);
		}
		shownBy = std::exchange(changedBy, RowsBy::Work);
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
		readTools(world);
		listRows();
	}

	void WorkPrioritiesModel::readTools(ecs::World& world) {
		ecs::ObtainableTools obtainable(world, assets::AssetRegistry::Get());
		decltype(tools)		 now;
		for (const Column& column : everyColumn) {
			if (column.id == ecs::kEveryone) {
				continue;
			}
			const auto*								hisMemory = world.getComponent<ecs::Memory>(column.id);
			std::map<std::string, ecs::ToolAccess>& his = now[column.id];
			for (const ecs::WorkRowNeeds& asked : needs) {
				for (const std::string& toolType : asked.tools) {
					if (!toolType.empty() && !his.contains(toolType)) {
						his.emplace(toolType, obtainable.accessOf(toolType, column.id, hisMemory));
					}
				}
			}
		}
		// All a cell shows of it is that he has none.
		const auto showsNone = [](const auto& tool) { return hasNone(tool.second); };
		viewChanged = viewChanged || !std::ranges::equal(now, tools, [&](const auto& his, const auto& before) {
			return his.first == before.first && std::ranges::equal(his.second, before.second, {}, showsNone, showsNone);
		});
		tools = std::move(now);
	}

	const ecs::WorkTable::Colonist* WorkPrioritiesModel::readingOf(ecs::EntityID colonist) const {
		const auto his = std::ranges::find(table.colonists, colonist, &ecs::WorkTable::Colonist::entity);
		return his != table.colonists.end() ? &*his : nullptr;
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
				return namesUnder(row, [this](uint32_t index) { return table.rows[index].open > 0 && table.rows[index].allowed == 0; }) +
					   ": not allowed";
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

	template <typename IsOne>
	std::string WorkPrioritiesModel::namesUnder(RowHandle row, IsOne&& isOne) const {
		std::string names;
		for (uint32_t index = row.index + 1; index < library.workRows[row.index].branchEnd; ++index) {
			bool under = false;
			for (uint32_t below = index + 1; below < library.workRows[index].branchEnd; ++below) {
				under = under || isOne(below);
			}
			if (isOne(index) && !under) {
				names += (names.empty() ? "" : ", ") + library.workRows[index].label;
			}
		}
		return names.empty() ? "Other work" : names;
	}

	void WorkPrioritiesModel::readColumns(ecs::World& world) {
		const std::vector<Column> before = std::exchange(everyColumn, {{.id = ecs::kEveryone, .name = "Everyone", .heading = "Everyone"}});
		for (adapters::ColonistData& colonist : adapters::getColonists(world)) {
			std::string heading = adapters::firstNameOf(colonist.name);
			everyColumn.push_back({.id = colonist.id, .name = std::move(colonist.name), .heading = std::move(heading)});
		}
		// The world's order changes as a colonist goes; those who stay keep theirs, and a newcomer goes last.
		std::ranges::stable_sort(everyColumn, {}, [&before](const Column& column) {
			return std::ranges::find(before, column.id, &Column::id) - before.begin();
		});
		tellApart(everyColumn);
		narrowColumns(world);
	}

	void WorkPrioritiesModel::narrowColumns(const ecs::World& world) {
		std::erase_if(filtered.colonists, [&](ecs::EntityID colonist) {
			return std::ranges::find(everyColumn, colonist, &Column::id) == everyColumn.end();
		});
		shownColumns.clear();
		std::ranges::copy_if(everyColumn, std::back_inserter(shownColumns), [&](const Column& column) {
			return column.id == ecs::kEveryone || filtered.colonists.empty() ||
				   std::ranges::find(filtered.colonists, column.id) != filtered.colonists.end();
		});
		for (uint32_t index = 0; index < set.size(); ++index) {
			const auto differs = [&](const Column& column) {
				return ecs::workPriorityOf(world, column.id, {index}).setting != ecs::workPriorityOn();
			};
			set[index] = std::ranges::any_of(everyColumn, differs);
			changed[index] = std::ranges::any_of(shownColumns, [&](const Column& column) {
				return (column.id != ecs::kEveryone || filtered.colonists.empty()) && differs(column);
			});
		}
	}

	bool WorkPrioritiesModel::isWanted(uint32_t row) const {
		const bool open = shownNumbers[row].open > 0;
		if (!looksForRows()) {
			return library.workRows[row].depth == 0 || everyRow || set[row] || doneLately[row] || open;
		}
		return (!filtered.openWork || open) && (!filtered.changed || changed[row]) &&
			   lowerCase(library.workRows[row].label).find(searched) != std::string::npos;
	}

	void WorkPrioritiesModel::listRows() {
		for (uint32_t index = 0; index < listed.size(); ++index) {
			if (isWanted(index)) {
				for (RowHandle row{index}; row.valid() && !listed[row.index]; row = library.workRows[row.index].parent) {
					listed[row.index] = true;
				}
			}
		}
		showRows();
	}

	void WorkPrioritiesModel::relist() {
		changedBy = RowsBy::Search;
		listed.assign(listed.size(), false);
		listRows();
	}

	void WorkPrioritiesModel::showRows() {
		const std::vector<bool>& folded = folds();
		const std::vector<Row>	 before = std::exchange(shownRows, {});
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
		for (const Column& column : everyColumn) {
			const ecs::WorkTable::Colonist* his = readingOf(column.id);
			if (his != nullptr && his->idle && (!row.has_value() || his->allowed[row->index])) {
				names.push_back(column.name);
			}
		}
		return names;
	}

	std::vector<WorkPrioritiesModel::HoverLine> WorkPrioritiesModel::heldUp(ecs::World& world, RowHandle row) const {
		const std::vector<ecs::ColonistStall> stalls = world.getSystem<ecs::WorkHistorySystem>().stallsByColonist(row);
		std::vector<HoverLine>				  each;
		for (const Column& column : everyColumn) {
			if (const auto his = std::ranges::find(stalls, column.id, &ecs::ColonistStall::colonist); his != stalls.end()) {
				std::string says = reasonOf(world, column.id, his->reason);
				each.push_back({.of = column.name, .says = says.empty() ? "Idle" : std::move(says)});
			}
		}
		return each;
	}

	WorkPrioritiesModel::Hover WorkPrioritiesModel::cellHover(ecs::World& world, ecs::EntityID column, RowHandle row) const {
		if (column == ecs::kEveryone) {
			return everyonesHover(world, row);
		}
		const ecs::WorkTable::Colonist* his = readingOf(column);
		const auto						shown = std::ranges::find(everyColumn, column, &Column::id);
		if (his == nullptr || shown == everyColumn.end()) {
			return {};
		}
		Hover hover{.title = shown->name + ": " + library.workRows[row.index].label};

		const std::optional<double>& last = his->lastDoneAt[row.index];
		const bool on = his->row.valid() && his->row.index >= row.index && his->row.index < library.workRows[row.index].branchEnd;
		hover.lines.push_back(
			{.of = "Last done", .says = on ? "Now" : last.has_value() ? agoText(ecs::simulationSeconds(world) - *last) : "Never"}
		);

		const ecs::WorkRowNeeds& asked = needs[row.index];
		const auto				 isSaid = [&](const std::vector<std::string>& names) {
			  return !hasRowsUnder(library, row.index) || (names.size() == 1 && allNeedOne(names));
		};
		if (isSaid(asked.tools)) {
			for (const std::string& tool : asked.tools) {
				if (!tool.empty()) {
					const ecs::ToolAccess has = tools.at(column).at(tool);
					hover.lines.push_back(
						{.of = "Tool",
						 .says = tool + (allNeedOne(asked.tools) ? "" : " for some of it") +
								 (has == ecs::ToolAccess::Own ? ", has one"
								  : hasNone(has)			  ? ", has none"
															  : ", could get one")}
					);
				}
			}
		}
		if (isSaid(asked.skills)) {
			std::string levels;
			for (const std::string& skill : asked.skills) {
				if (!skill.empty()) {
					levels += (levels.empty() ? "" : ", ") + skill + " " + std::to_string(skillLevel(world, column, skill));
				}
			}
			if (!levels.empty()) {
				hover.lines.push_back({.of = "Skill", .says = std::move(levels)});
			}
		}
		if (numbers(row).held) {
			std::string why = whyNot(world, column, row, his->allowed[row.index]);
			if (!why.empty()) {
				hover.lines.push_back({.of = "Why not", .says = std::move(why)});
			}
		}
		return hover;
	}

	WorkPrioritiesModel::Hover WorkPrioritiesModel::everyonesHover(const ecs::World& world, RowHandle row) const {
		const Cell starts = ownCell(world, ecs::kEveryone, row);
		if (starts == cell(world, ecs::kEveryone, row)) {
			return {};
		}
		std::string says;
		switch (starts.mark) {
			case Mark::On: says = "Starts with it on"; break;
			case Mark::Off: says = "Starts with it off"; break;
			case Mark::Mixed: says = "Starts with a mix"; break;
			case Mark::Level: says = "Starts with it at " + std::to_string(starts.level); break;
		}
		return {.title = "Everyone: " + library.workRows[row.index].label, .lines = {{.of = "A newcomer", .says = std::move(says)}}};
	}

	std::string WorkPrioritiesModel::whyNot(ecs::World& world, ecs::EntityID colonist, RowHandle row, bool allowedSome) const {
		const std::vector<ecs::WorkStallReason> stalls = world.getSystem<ecs::WorkHistorySystem>().stallsOf(colonist);
		const ecs::WorkStallReason&				reason = stalls[row.index];
		if (reason.stall == ecs::WorkStall::None) {
			return {};
		}
		std::string says = reasonOf(world, colonist, reason);
		if (reason.stall == ecs::WorkStall::EveryoneBusy) {
			const bool some = std::any_of(
				stalls.begin() + row.index, stalls.begin() + library.workRows[row.index].branchEnd,
				[](const ecs::WorkStallReason& under) {
					return under.stall != ecs::WorkStall::None && under.stall != ecs::WorkStall::EveryoneBusy;
				}
			);
			return some ? "" : says;
		}
		if (!hasRowsUnder(library, row.index) || (reason.stall == ecs::WorkStall::NobodyAllowed && !allowedSome)) {
			return says;
		}
		says.front() = static_cast<char>(std::tolower(static_cast<unsigned char>(says.front())));
		return namesUnder(row, [&](uint32_t index) { return stalls[index].stall == reason.stall; }) + ": " + says;
	}

	WorkPrioritiesModel::Hover WorkPrioritiesModel::headHover(ecs::World& world, ecs::EntityID column) const {
		const ecs::WorkTable::Colonist* his = readingOf(column);
		const auto						shown = std::ranges::find(everyColumn, column, &Column::id);
		if (his == nullptr || shown == everyColumn.end()) {
			return {};
		}
		std::string says = doingOf(world, column);
		if (his->idle && his->noWork == ecs::NoWorkReason::NothingOpen) {
			says = "Idle: no work open";
		} else if (his->idle && his->noWork == ecs::NoWorkReason::NothingAllowedWithinReach) {
			const std::vector<std::string> lacked = world.getSystem<ecs::WorkHistorySystem>().onlyToolsMissingFor(column);
			says = lacked.empty() ? "Idle: nothing allowed within reach" : "Idle: has no " + joined(lacked);
		} else if (says.empty()) {
			says = "Idle";
		}
		return {.title = shown->name, .lines = {{.of = std::move(says)}}};
	}

	void WorkPrioritiesModel::setShowsAll(bool all) {
		if (everyRow != all) {
			everyRow = all;
			relist();
		}
	}

	void WorkPrioritiesModel::setSearch(std::string_view text) {
		std::string wanted;
		for (const char each : lowerCase(text)) {
			if (each != ' ' || (!wanted.empty() && wanted.back() != ' ')) {
				wanted += each;
			}
		}
		if (wanted.ends_with(' ')) {
			wanted.pop_back();
		}
		if (wanted != searched) {
			searched = std::move(wanted);
			foldedWhileLooking.assign(foldedWhileLooking.size(), false);
			relist();
		}
	}

	void WorkPrioritiesModel::setFilter(const ecs::World& world, Filter wanted) {
		if (wanted == filtered) {
			return;
		}
		// Whose settings differ is of the colonists shown.
		if (wanted.openWork != filtered.openWork || wanted.changed != filtered.changed || wanted.changed) {
			foldedWhileLooking.assign(foldedWhileLooking.size(), false);
		}
		filtered = std::move(wanted);
		narrowColumns(world);
		relist();
		viewChanged = true;
	}

	std::string WorkPrioritiesModel::filterText() const {
		std::string text = filtered.openWork ? "Open work" : "";
		const auto	add = [&text](const std::string& part) { text += (text.empty() ? "" : ", ") + part; };
		if (filtered.changed) {
			add("Changed");
		}
		if (filtered.colonists.size() == 1) {
			add(shownColumns.back().heading);
		} else if (!filtered.colonists.empty()) {
			add(std::to_string(filtered.colonists.size()) + " colonists");
		}
		return text;
	}

	WorkPrioritiesModel::Cell WorkPrioritiesModel::markedAs(const std::optional<ecs::WorkPrioritySetting>& setting, bool allAllowed) const {
		if (setting.has_value() && setting->forbidden) {
			return {.mark = Mark::Off};
		}
		if (shownMode == Mode::Simple) {
			// Settings that differ only in their number are all on here.
			return {.mark = setting.has_value() || allAllowed ? Mark::On : Mark::Mixed};
		}
		return setting.has_value() ? Cell{.mark = Mark::Level, .level = *ecs::workLevelOf(*setting)} : Cell{.mark = Mark::Mixed};
	}

	WorkPrioritiesModel::Cell WorkPrioritiesModel::ownCell(const ecs::World& world, ecs::EntityID column, RowHandle row) const {
		const bool mixed = ecs::branchIsMixed(world, library.workRows, column, row);
		return markedAs(
			mixed ? std::nullopt : std::optional(ecs::workPriorityOf(world, column, row).setting), allAllowed(world, column, row)
		);
	}

	WorkPrioritiesModel::Cell WorkPrioritiesModel::cell(const ecs::World& world, ecs::EntityID column, RowHandle row) const {
		if (column == ecs::kEveryone && everyColumn.size() > 1) {
			return markedAs(ecs::sharedWorkPriority(world, library.workRows, row), std::ranges::all_of(everyColumn, [&](const Column& each) {
				return each.id == ecs::kEveryone || allAllowed(world, each.id, row);
			}));
		}
		Cell shown = ownCell(world, column, row);
		if (column == ecs::kEveryone) {
			return shown;
		}
		if (!hasRowsUnder(library, row.index)) {
			for (const std::string& skill : needs[row.index].skills) {
				if (!skill.empty()) {
					shown.skill = std::max(shown.skill.value_or(0), skillLevel(world, column, skill));
				}
			}
		}
		const std::vector<std::string>& asked = needs[row.index].tools;
		const auto						his = tools.find(column);
		shown.dimmed = his != tools.end() && allNeedOne(asked) &&
					   std::ranges::all_of(asked, [&](const std::string& tool) { return hasNone(his->second.at(tool)); });
		return shown;
	}

	bool WorkPrioritiesModel::allAllowed(const ecs::World& world, ecs::EntityID column, RowHandle row) const {
		for (uint32_t index = row.index; index < library.workRows[row.index].branchEnd; ++index) {
			if (ecs::workPriorityOf(world, column, {index}).setting.forbidden) {
				return false;
			}
		}
		return true;
	}

	void WorkPrioritiesModel::setMode(Mode mode) {
		if (shownMode != mode) {
			shownMode = mode;
			viewChanged = true;
		}
	}

	void WorkPrioritiesModel::toggleFold(RowHandle row) {
		std::vector<bool>& now = folds();
		now[row.index] = !now[row.index];
		changedBy = std::max(changedBy, RowsBy::Fold);
		showRows();
	}

	void WorkPrioritiesModel::toggle(ecs::World& world, ecs::EntityID column, RowHandle row) const {
		const bool on = cell(world, column, row).mark == Mark::On;
		ecs::setWorkPriority(world, library.workRows, column, row, on ? ecs::kWorkForbidden : ecs::workPriorityOn());
		ecs::matchGroupsToRows(world, library.workRows, column);
	}

	void WorkPrioritiesModel::setLevel(ecs::World& world, ecs::EntityID column, RowHandle row, std::optional<int> level) const {
		ecs::setWorkPriority(world, library.workRows, column, row, level.has_value() ? ecs::workPriorityAt(*level) : ecs::kWorkForbidden);
		ecs::matchGroupsToRows(world, library.workRows, column);
	}

	std::vector<WorkPrioritiesModel::Column> WorkPrioritiesModel::copyTargets(ecs::EntityID from) const {
		std::vector<Column> targets;
		for (const Column& column : everyColumn) {
			if (column.id != from && column.id != ecs::kEveryone) {
				targets.push_back(column);
			}
		}
		targets.push_back(everyColumn.front());
		return targets;
	}

	void WorkPrioritiesModel::copy(ecs::World& world, ecs::EntityID from, ecs::EntityID to) const {
		ecs::copyWorkPriorities(world, from, to);
	}

} // namespace world_sim
