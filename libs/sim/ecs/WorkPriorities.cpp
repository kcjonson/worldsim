#include "WorkPriorities.h"

#include "ColonyMembership.h"
#include "World.h"
#include "components/Needs.h"

#include <assets/PriorityConfig.h>

#include <algorithm>
#include <cassert>
#include <vector>

namespace ecs {

	namespace {

		using RowHandle = assets::EntryHandle<assets::WorkRow>;

		/// On the one entity that holds Everyone's column, made at the first write so a colony that never opens the table has
		/// the entity ids it always had.
		struct EveryonesColumn {
			uint64_t revision = 0;
		};

		EntityID everyonesEntity(const World& world) {
			EntityID everyone = kInvalidEntity;
			world.visitEach<EveryonesColumn>([&](EntityID entity, const EveryonesColumn&) {
				everyone = entity;
				return false;
			});
			return everyone;
		}

		const WorkPriorities* columnOf(const World& world, EntityID column) {
			return world.getComponent<WorkPriorities>(column == kEveryone ? everyonesEntity(world) : column);
		}

		WorkPrioritySetting settingIn(const WorkPriorities* column, uint32_t row) {
			return column != nullptr && row < column->settings.size() ? column->settings[row] : workPriorityOn();
		}

		std::vector<WorkPriorities::SetRow>::const_iterator firstSetFrom(const WorkPriorities& column, uint32_t row) {
			return std::ranges::lower_bound(column.setRows, row, {}, [](const WorkPriorities::SetRow& set) { return set.row.index; });
		}

		std::vector<EntityID> colonistsOf(const World& world) {
			std::vector<EntityID> colonists;
			world.visitEach<ColonyMember>([&](EntityID entity, const ColonyMember&) {
				colonists.push_back(entity);
				return true;
			});
			return colonists;
		}

		/// The entities a write to `column` is made to: his own, or Everyone's and each colonist's. Moves the revision.
		std::vector<EntityID> written(World& world, EntityID column) {
			if (column != kEveryone && !isColonyMember(world, column)) {
				return {};
			}
			EntityID everyone = everyonesEntity(world);
			if (everyone == kInvalidEntity) {
				everyone = world.createEntity();
				world.addComponent<EveryonesColumn>(everyone);
			}
			++world.getComponent<EveryonesColumn>(everyone)->revision;
			if (column != kEveryone) {
				return {column};
			}
			std::vector<EntityID> entities = colonistsOf(world);
			entities.push_back(everyone);
			return entities;
		}

		/// Work out what every row comes to. A row stands after the one it is under, so the nearest that is set is the last to
		/// fill its branch.
		void resolve(WorkPriorities& column, std::span<const uint32_t> branchEnds) {
			column.settings.assign(column.setRows.empty() ? 0 : branchEnds.size(), workPriorityOn());
			for (const WorkPriorities::SetRow& set : column.setRows) {
				std::fill(column.settings.begin() + set.row.index, column.settings.begin() + branchEnds[set.row.index], set.setting);
			}
		}

		void setRow(WorkPriorities& column, std::span<const uint32_t> branchEnds, uint32_t row, const WorkPrioritySetting& setting) {
			const auto branch = column.setRows.erase(firstSetFrom(column, row), firstSetFrom(column, branchEnds[row]));
			column.setRows.insert(branch, {.row = {row}, .setting = setting});
			resolve(column, branchEnds);
		}

		std::vector<uint32_t> branchEndsOf(std::span<const assets::WorkRow> rows) {
			std::vector<uint32_t> ends;
			ends.reserve(rows.size());
			for (const assets::WorkRow& row : rows) {
				ends.push_back(row.branchEnd);
			}
			return ends;
		}

		/// What a group set to `own` comes to: the one setting the rows `under` it have. On, for some that are all on at
		/// different numbers under a group that is off; with no agreement, or none under it, `own`.
		WorkPrioritySetting groupSetting(const WorkPrioritySetting& own, std::span<const WorkPrioritySetting> under) {
			if (std::ranges::all_of(under, [&](const WorkPrioritySetting& each) { return each == under.front(); })) {
				return under.empty() ? own : under.front();
			}
			return own.forbidden && std::ranges::none_of(under, &WorkPrioritySetting::forbidden) ? workPriorityOn() : own;
		}

	} // namespace

	WorkPrioritySetting workPriorityAt(int level) {
		return {.value = assets::PriorityConfig::Get().workValueAt(std::clamp(level, 1, assets::kLowestWorkLevel))};
	}

	WorkPrioritySetting workPriorityOn() {
		return {.value = assets::PriorityConfig::Get().workValueOn()};
	}

	float workPriorityPoints(const WorkPrioritySetting& setting) {
		return setting.forbidden ? 0.0F : assets::PriorityConfig::Get().calculateWorkPriorityBonus(setting.value);
	}

	float seekLevelOf(const Need& need, const WorkPrioritySetting& setting) {
		if (setting.forbidden) {
			return 0.0F;
		}
		// At a level of 100 he would go again the moment the need drains at all.
		const float highest = (need.seekThreshold + 100.0F) / 2.0F;
		return std::clamp(need.seekThreshold + assets::PriorityConfig::Get().calculateSeekShift(setting.value), need.urgentThreshold, highest);
	}

	std::optional<int> workLevelOf(const WorkPrioritySetting& setting) {
		return setting.forbidden ? std::nullopt : std::optional(assets::PriorityConfig::Get().workLevelOf(setting.value));
	}

	WorkPriority workPriorityOf(const World& world, EntityID column, RowHandle row) {
		const WorkPriorities* found = columnOf(world, column);
		if (found == nullptr) {
			return {.setting = workPriorityOn()};
		}
		const auto set = firstSetFrom(*found, row.index);
		return {.setting = settingIn(found, row.index), .setHere = set != found->setRows.cend() && set->row == row};
	}

	std::vector<uint32_t> forbiddenWorkRows(const World& world, EntityID column) {
		std::vector<uint32_t> forbidden;
		if (const WorkPriorities* found = columnOf(world, column)) {
			for (uint32_t row = 0; row < found->settings.size(); ++row) {
				if (found->settings[row].forbidden) {
					forbidden.push_back(row);
				}
			}
		}
		return forbidden;
	}

	bool branchIsMixed(const World& world, std::span<const assets::WorkRow> rows, EntityID column, RowHandle row) {
		assert(row.index < rows.size());
		const WorkPriorities*	  found = columnOf(world, column);
		const WorkPrioritySetting own = settingIn(found, row.index);
		for (uint32_t under = row.index + 1; under < rows[row.index].branchEnd; ++under) {
			if (settingIn(found, under) != own) {
				return true;
			}
		}
		return false;
	}

	std::optional<WorkPrioritySetting> sharedWorkPriority(const World& world, std::span<const assets::WorkRow> rows, RowHandle row) {
		std::vector<EntityID> columns = colonistsOf(world);
		if (columns.empty()) {
			columns.push_back(kEveryone);
		}
		const WorkPrioritySetting shared = workPriorityOf(world, columns.front(), row).setting;
		for (const EntityID column : columns) {
			if (workPriorityOf(world, column, row).setting != shared || branchIsMixed(world, rows, column, row)) {
				return std::nullopt;
			}
		}
		return shared;
	}

	uint64_t workPrioritiesRevision(const World& world) {
		const auto* writes = world.getComponent<EveryonesColumn>(everyonesEntity(world));
		return (writes != nullptr ? writes->revision : 0) + world.revisionOf<ColonyMember>();
	}

	void setWorkPriority(
		World& world, std::span<const assets::WorkRow> rows, EntityID column, RowHandle row, WorkPrioritySetting setting
	) {
		assert(row.index < rows.size());
		setting.value = setting.forbidden ? 0 : std::clamp(setting.value, 0, assets::kTopWorkValue);
		const std::vector<EntityID> entities = written(world, column);
		if (entities.empty()) {
			return;
		}
		const std::vector<uint32_t> branchEnds = branchEndsOf(rows);
		for (const EntityID entity : entities) {
			WorkPriorities* priorities = world.getComponent<WorkPriorities>(entity);
			setRow(priorities != nullptr ? *priorities : world.addComponent<WorkPriorities>(entity), branchEnds, row.index, setting);
		}
	}

	void clearWorkPriority(World& world, std::span<const assets::WorkRow> rows, EntityID column, RowHandle row) {
		assert(row.index < rows.size());
		for (const EntityID entity : written(world, column)) {
			if (WorkPriorities* priorities = world.getComponent<WorkPriorities>(entity)) {
				std::erase_if(priorities->setRows, [&](const WorkPriorities::SetRow& set) { return set.row == row; });
				resolve(*priorities, branchEndsOf(rows));
			}
		}
	}

	void copyWorkPriorities(World& world, EntityID from, EntityID to) {
		const WorkPriorities* source = columnOf(world, from);
		if (source == nullptr && to != kEveryone && columnOf(world, to) == nullptr) {
			return;
		}
		const WorkPriorities  copied = source != nullptr ? *source : WorkPriorities{};
		for (const EntityID entity : written(world, to)) {
			world.addComponent<WorkPriorities>(entity, copied);
		}
	}

	void matchGroupsToRows(World& world, std::span<const assets::WorkRow> rows, EntityID column) {
		const std::vector<uint32_t> branchEnds = branchEndsOf(rows);
		for (const EntityID entity : written(world, column)) {
			WorkPriorities* priorities = world.getComponent<WorkPriorities>(entity);
			if (priorities == nullptr || priorities->setRows.empty()) {
				continue;
			}
			std::vector<WorkPrioritySetting> wanted = priorities->settings;
			for (auto row = static_cast<uint32_t>(wanted.size()); row-- > 0;) {
				const std::span<const WorkPrioritySetting> all = wanted;
				wanted[row] = groupSetting(all[row], all.subspan(row + 1, branchEnds[row] - row - 1));
			}
			// A row stands before those under it, so setting it and then them leaves each as wanted.
			for (uint32_t row = 0; row < wanted.size(); ++row) {
				if (priorities->settings[row] != wanted[row]) {
					setRow(*priorities, branchEnds, row, wanted[row]);
				}
			}
		}
	}

	void forgetWorkPriorities(World& world) {
		std::vector<EntityID> columns;
		world.visitEach<WorkPriorities>([&](EntityID entity, const WorkPriorities&) {
			columns.push_back(entity);
			return true;
		});
		if (columns.empty()) {
			return;
		}
		for (const EntityID column : columns) {
			world.removeComponent<WorkPriorities>(column);
		}
		++world.getComponent<EveryonesColumn>(everyonesEntity(world))->revision;
	}

} // namespace ecs
