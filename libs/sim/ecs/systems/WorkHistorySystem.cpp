#include "WorkHistorySystem.h"

#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../WorkPriorities.h"
#include "../World.h"
#include "../components/PlayerControlled.h"
#include "../components/Task.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ecs {

	namespace {
		constexpr std::int64_t kMinutesAnHour = 60;
		constexpr std::int64_t kMinutesBetweenCounts = 30;
		/// The most one sample stands for. No frame of play spans this; the clock skipped ahead by a dev command does, and
		/// nobody worked through that.
		constexpr std::int64_t kMostMinutesASample = 10;
	} // namespace

	void WorkHistorySystem::setEntries(const assets::EntryLibrary* library) {
		entries = library;
		const std::size_t rows = library != nullptr ? library->workRows.size() : 0U;
		takesWork = library != nullptr ? rowsTakingWork(*library) : std::vector<bool>{};
		minuteSampled.reset();
		hourSampled.reset();
		done.clear();
		openHours.clear();
		open.assign(rows, 0U);
		untouchedSince.assign(rows, std::nullopt);
		tasksBefore.clear();
		for (auto [colonist, task] : world->view<Task>()) {
			if (task.chain.row.valid()) {
				tasksBefore.push_back(task.instanceId);
			}
		}
		std::vector<EntityID> keeping;
		for (auto [colonist, history] : world->view<WorkHistory>()) {
			keeping.push_back(colonist);
		}
		for (const EntityID colonist : keeping) {
			world->removeComponent<WorkHistory>(colonist);
		}
	}

	template <typename Visit>
	void WorkHistorySystem::upward(assets::EntryHandle<assets::WorkRow> row, Visit&& visit) const {
		for (; row.valid(); row = entries->workRows[row.index].parent) {
			visit(row.index);
		}
	}

	assets::EntryHandle<assets::WorkRow> WorkHistorySystem::rowOf(const Task& task) const {
		const bool current = task.chain.active() && std::ranges::find(tasksBefore, task.instanceId) == tasksBefore.end();
		return current ? task.chain.row : assets::EntryHandle<assets::WorkRow>{};
	}

	void WorkHistorySystem::update(float /*deltaTime*/) {
		if (entries == nullptr) {
			return;
		}
		const auto minute = static_cast<std::int64_t>(std::floor(simulationSeconds(*world) / kSimulationSecondsPerGameMinute));
		if (minuteSampled == minute) {
			return;
		}
		const std::int64_t since = minuteSampled.has_value() ? minute - *minuteSampled : 0;
		const bool counts = !minuteSampled.has_value() || minute / kMinutesBetweenCounts != *minuteSampled / kMinutesBetweenCounts;
		minuteSampled = minute;
		startHour(minute / kMinutesAnHour);
		sample(static_cast<float>(std::min(since, kMostMinutesASample)) / static_cast<float>(kMinutesAnHour));
		if (counts) {
			recount();
		}
		if (hourSampled != minute / kMinutesAnHour) {
			// The hours a skipped clock passed over are filled with what stands now, so each entry stays an hour.
			const std::int64_t hours = hourSampled.has_value() ? minute / kMinutesAnHour - *hourSampled : 1;
			for (std::int64_t hour = 0; hour < std::min(hours, static_cast<std::int64_t>(kOpenHistoryHours)); ++hour) {
				openHours.push_back(open);
				if (openHours.size() > kOpenHistoryHours) {
					openHours.pop_front();
				}
			}
			hourSampled = minute / kMinutesAnHour;
		}
	}

	void WorkHistorySystem::startHour(std::int64_t hour) {
		if (done.empty()) {
			done.emplace_back(entries->workRows.size(), 0.0F);
			return;
		}
		const std::int64_t passed = hour - *hourSampled;
		for (std::int64_t each = 0; each < std::min(passed, static_cast<std::int64_t>(kHoursADay)); ++each) {
			done.emplace_back(entries->workRows.size(), 0.0F);
			if (done.size() > kHoursADay) {
				done.pop_front();
			}
		}
	}

	void WorkHistorySystem::sample(float hours) {
		const double now = simulationSeconds(*world);
		std::erase_if(tasksBefore, [&](uint64_t instance) {
			bool running = false;
			world->visitEach<Task>([&](EntityID, const Task& task) {
				running = task.chain.active() && task.instanceId == instance;
				return !running;
			});
			return !running;
		});
		std::vector<std::pair<EntityID, assets::EntryHandle<assets::WorkRow>>> working;
		for (auto [colonist, task, member] : world->view<Task, ColonyMember>()) {
			if (const auto row = rowOf(task); row.valid()) {
				working.emplace_back(colonist, row);
			}
		}
		for (const auto& [colonist, row] : working) {
			if (!world->hasComponent<WorkHistory>(colonist)) {
				world->addComponent<WorkHistory>(colonist, WorkHistory{});
			}
			auto& lastDoneAt = world->getComponent<WorkHistory>(colonist)->lastDoneAt;
			lastDoneAt.resize(entries->workRows.size());
			upward(row, [&](uint32_t index) {
				done.back()[index] += hours;
				lastDoneAt[index] = now;
				untouchedSince[index].reset();
			});
		}
		for (std::size_t row = 0; row < open.size(); ++row) {
			const bool workedNow = std::ranges::any_of(working, [&](const auto& each) {
				return each.second.index >= row && each.second.index < entries->workRows[row].branchEnd;
			});
			if (open[row] > 0 && !workedNow && !untouchedSince[row].has_value()) {
				untouchedSince[row] = now;
			}
		}
	}

	void WorkHistorySystem::recount() {
		open = countOpenWork(*world, *entries).open;
		for (std::size_t row = 0; row < open.size(); ++row) {
			if (open[row] == 0) {
				untouchedSince[row].reset();
			}
		}
	}

	WorkTable WorkHistorySystem::table() {
		WorkTable table;
		if (entries == nullptr) {
			return table;
		}
		const double		now = simulationSeconds(*world);
		const OpenWorkCount count = countOpenWork(*world, *entries);
		const std::size_t	rows = entries->workRows.size();
		WorkStalls			stalls(*world, *entries, count);
		std::vector<bool>	workedNow(rows, false);
		table.open = static_cast<uint32_t>(count.work.size());
		table.reads = count.reads;
		table.rows.resize(rows);

		world->visitEach<ColonyMember>([&](EntityID colonist, const ColonyMember&) {
			WorkTable::Colonist who{.entity = colonist, .idle = isIdle(*world, *entries, colonist)};
			if (const auto* task = world->getComponent<Task>(colonist)) {
				who.row = rowOf(*task);
				upward(who.row, [&](uint32_t row) { workedNow[row] = true; });
			}
			if (who.idle) {
				who.noWork = count.work.empty() ? NoWorkReason::NothingOpen : NoWorkReason::NothingAllowedWithinReach;
			} else if (world->hasComponent<PlayerControlled>(colonist) && standsIdle(*world, colonist)) {
				who.noWork = NoWorkReason::UnderControl;
			}
			const auto* history = world->getComponent<WorkHistory>(colonist);
			who.lastDoneAt = history != nullptr ? history->lastDoneAt : std::vector<std::optional<double>>(rows);
			table.idle += who.idle ? 1U : 0U;
			// He may do a row when he may do anything under it: a row over others that takes no work itself has no say.
			std::vector<bool>& may = who.allowed;
			may.assign(rows, false);
			for (uint32_t row = 0; row < rows; ++row) {
				const bool own = takesWork[row] || entries->workRows[row].branchEnd == row + 1;
				if (own && !workPriorityOf(*world, colonist, {row}).setting.forbidden) {
					upward({row}, [&](uint32_t above) { may[above] = true; });
				}
			}
			for (std::size_t row = 0; row < rows; ++row) {
				table.rows[row].allowed += may[row] ? 1U : 0U;
				table.rows[row].idle += may[row] && who.idle ? 1U : 0U;
			}
			table.colonists.push_back(std::move(who));
			return true;
		});

		for (uint32_t row = 0; row < rows; ++row) {
			WorkTable::Row& each = table.rows[row];
			each.open = count.open[row];
			for (const HourOfWork& hour : done) {
				each.hoursDone += hour[row];
			}
			for (const std::vector<uint32_t>& hour : openHours) {
				each.openByHour.push_back(hour[row]);
			}
			const bool stalled = each.open > 0 && !workedNow[row] && untouchedSince[row].has_value() &&
								 now - *untouchedSince[row] >= kStalledAfterSeconds;
			if (stalled) {
				each.stalled = stalls.of({row});
			}
		}
		return table;
	}

	std::vector<ColonistStall> WorkHistorySystem::stallsByColonist(assets::EntryHandle<assets::WorkRow> row) {
		std::vector<ColonistStall> each;
		const OpenWorkCount		   count = countOpenWork(*world, *entries);
		WorkStalls				   stalls(*world, *entries, count);
		world->visitEach<ColonyMember>([&](EntityID colonist, const ColonyMember&) {
			each.push_back({.colonist = colonist, .reason = stalls.of(row, colonist)});
			return true;
		});
		return each;
	}

	std::vector<WorkStallReason> WorkHistorySystem::stallsOf(EntityID colonist) {
		const OpenWorkCount			 count = countOpenWork(*world, *entries);
		WorkStalls					 stalls(*world, *entries, count);
		std::vector<WorkStallReason> each;
		for (uint32_t row = 0; row < entries->workRows.size(); ++row) {
			each.push_back(stalls.of({row}, colonist));
		}
		return each;
	}

	std::vector<std::string> WorkHistorySystem::onlyToolsMissingFor(EntityID colonist) {
		const OpenWorkCount count = countOpenWork(*world, *entries);
		return WorkStalls(*world, *entries, count).onlyToolsMissingFor(colonist);
	}

	std::unordered_map<uint64_t, RefillWait> WorkHistorySystem::refillWaits(const ClaimIndex& claims) const {
		return entries != nullptr ? ecs::refillWaits(*world, *entries, claims) : std::unordered_map<uint64_t, RefillWait>{};
	}

} // namespace ecs
