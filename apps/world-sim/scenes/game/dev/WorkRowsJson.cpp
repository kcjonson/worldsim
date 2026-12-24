#include "scenes/game/dev/WorkRowsJson.h"

#include "scenes/game/dev/DevJson.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/WorkHistorySystem.h>

#include <cstddef>
#include <optional>
#include <sstream>

namespace world_sim {

	namespace {

		const char* stallName(ecs::WorkStall stall) {
			switch (stall) {
				case ecs::WorkStall::None: break;
				case ecs::WorkStall::NobodyAllowed: return "nobody_allowed";
				case ecs::WorkStall::YetToLook: return "yet_to_look";
				case ecs::WorkStall::Missing: return "missing";
				case ecs::WorkStall::NotReady: return "not_ready";
				case ecs::WorkStall::NoRoom: return "no_room";
				case ecs::WorkStall::Unseen: return "unseen";
				case ecs::WorkStall::Unreachable: return "unreachable";
				case ecs::WorkStall::EveryoneBusy: return "everyone_busy";
			}
			return "";
		}

		std::string stalledJson(const ecs::WorkStallReason& stalled) {
			if (stalled.stall == ecs::WorkStall::None) {
				return "null";
			}
			std::string missing;
			for (const ecs::MissingForWork& each : stalled.missing) {
				missing += missing.empty() ? "" : ",";
				missing += each.item != 0		? "{\"item\":\"" + jsonEscape(assets::AssetRegistry::Get().getDefName(each.item)) + "\"}"
						   : !each.group.empty() ? "{\"group\":\"" + jsonEscape(each.group) + "\"}"
										  : "{\"tool\":\"" + jsonEscape(each.tool) + "\"}";
			}
			return std::string("{\"why\":\"") + stallName(stalled.stall) + "\",\"missing\":[" + missing + "]}";
		}

		/// What he is on, by the kind of entry it came from, with the need he is meeting.
		std::string onJson(const ecs::World& world, ecs::EntityID colonist) {
			const auto* task = world.getComponent<ecs::Task>(colonist);
			const auto	kind = task != nullptr && task->chain.active() ? task->chain.entryKind : ecs::ChainEntryKind::None;
			switch (kind) {
				case ecs::ChainEntryKind::None: break;
				case ecs::ChainEntryKind::Work: return "\"on\":\"work\"";
				case ecs::ChainEntryKind::Idle: return "\"on\":\"idle\"";
				case ecs::ChainEntryKind::Order: return "\"on\":\"order\"";
				case ecs::ChainEntryKind::LowMood: return "\"on\":\"episode\"";
				case ecs::ChainEntryKind::Change: return "\"on\":\"clothes\"";
				case ecs::ChainEntryKind::Need: {
					const auto* needs = world.getComponent<ecs::NeedsComponent>(colonist);
					for (std::size_t slot = 0; needs != nullptr && slot < needs->all().size(); ++slot) {
						if ((task->chain.needs & ecs::slotBit(slot)) != 0) {
							return "\"on\":\"need\",\"need\":\"" + jsonEscape(needs->nameOf(slot)) + "\"";
						}
					}
					return "\"on\":\"need\"";
				}
			}
			return "\"on\":\"none\"";
		}

		const char* noWorkName(const std::optional<ecs::NoWorkReason>& reason) {
			if (!reason.has_value()) {
				return "null";
			}
			switch (*reason) {
				case ecs::NoWorkReason::NothingOpen: return "\"nothing_open\"";
				case ecs::NoWorkReason::NothingAllowedWithinReach: return "\"nothing_allowed_within_reach\"";
				case ecs::NoWorkReason::UnderControl: return "\"under_control\"";
			}
			return "null";
		}

	} // namespace

	std::string workRowsJson(const ecs::World& world, const assets::EntryLibrary& library, const ecs::WorkTable& table) {
		std::ostringstream out;
		out << "{\"open\":" << table.open << ",\"idle\":" << table.idle << ",\"reads\":{\"goals\":" << table.reads.goals
			<< ",\"storageContainers\":" << table.reads.storageContainers << ",\"roomChecks\":" << table.reads.roomChecks
			<< ",\"piles\":" << table.reads.piles << "},\"rows\":[";
		for (std::size_t row = 0; row < table.rows.size(); ++row) {
			const ecs::WorkTable::Row& each = table.rows[row];
			out << (row > 0 ? "," : "") << "{\"id\":\"" << jsonEscape(library.workRows[row].id) << "\",\"open\":" << each.open
				<< ",\"hoursDone\":" << jsonNumber(each.hoursDone) << ",\"allowed\":" << each.allowed << ",\"idle\":" << each.idle
				<< ",\"stalled\":" << stalledJson(each.stalled) << ",\"openByHour\":[";
			for (std::size_t hour = 0; hour < each.openByHour.size(); ++hour) {
				out << (hour > 0 ? "," : "") << each.openByHour[hour];
			}
			out << "]}";
		}
		out << "],\"colonists\":[";
		const double now = world.getSystem<ecs::TimeSystem>().simulationSeconds();
		for (std::size_t index = 0; index < table.colonists.size(); ++index) {
			const ecs::WorkTable::Colonist& each = table.colonists[index];
			const auto*						colonist = world.getComponent<ecs::Colonist>(each.entity);
			out << (index > 0 ? "," : "") << "{\"colonist\":" << static_cast<unsigned long long>(each.entity) << ",\"name\":\""
				<< jsonEscape(colonist != nullptr ? colonist->name : std::string()) << "\",\"idle\":" << (each.idle ? "true" : "false")
				<< ",\"noWork\":" << noWorkName(each.noWork) << "," << onJson(world, each.entity) << ",\"row\":"
				<< (each.row.valid() ? "\"" + jsonEscape(library.workRows[each.row.index].id) + "\"" : std::string("null")) << ",\"lastDone\":{";
			bool first = true;
			for (std::size_t row = 0; row < each.lastDoneAt.size(); ++row) {
				if (each.lastDoneAt[row].has_value()) {
					out << (first ? "" : ",") << "\"" << jsonEscape(library.workRows[row].id)
						<< "\":" << jsonNumber((now - *each.lastDoneAt[row]) / ecs::kSimulationSecondsPerGameHour);
					first = false;
				}
			}
			out << "}}";
		}
		out << "]}";
		return out.str();
	}

} // namespace world_sim
