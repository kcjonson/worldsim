#include "scenes/game/dev/WorkPriorityCommand.h"

#include "scenes/game/dev/DevJson.h"

#include <assets/Entries.h>
#include <assets/PriorityConfig.h>
#include <ecs/ColonyMembership.h>
#include <ecs/WorkPriorities.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <sstream>

namespace world_sim {

	namespace {

		template <typename Number>
		std::optional<Number> wholeNumber(const std::string& text) {
			Number	   read = 0;
			const auto end = text.data() + text.size();
			const auto [last, error] = std::from_chars(text.data(), end, read);
			return !text.empty() && error == std::errc{} && last == end ? std::optional(read) : std::nullopt;
		}

		/// `rows` of the table as members of a JSON object, each row's id and `cell(row)`; one with no cell is left out.
		template <typename Cell>
		std::string rowsJson(const assets::EntryLibrary& library, Cell cell) {
			std::ostringstream out;
			out << "{";
			bool first = true;
			for (uint32_t row = 0; row < library.workRows.size(); ++row) {
				const std::optional<std::string> text = cell(assets::EntryHandle<assets::WorkRow>{row});
				if (text.has_value()) {
					out << (first ? "" : ",") << "\"" << jsonEscape(library.workRows[row].id) << "\":" << *text;
					first = false;
				}
			}
			out << "}";
			return out.str();
		}

		std::string cellJson(const ecs::WorkPrioritySetting& setting) {
			const std::optional<int> level = ecs::workLevelOf(setting);
			return level.has_value() ? std::to_string(*level) : "\"forbid\"";
		}

		std::string columnJson(const ecs::World& world, const assets::EntryLibrary& library, ecs::EntityID column) {
			return "\"set\":" + rowsJson(library, [&](assets::EntryHandle<assets::WorkRow> row) {
					   const ecs::WorkPriority cell = ecs::workPriorityOf(world, column, row);
					   return cell.setHere ? std::optional(cellJson(cell.setting)) : std::nullopt;
				   }) +
				   ",\"rows\":" + rowsJson(library, [&](assets::EntryHandle<assets::WorkRow> row) {
					   return std::optional(cellJson(ecs::workPriorityOf(world, column, row).setting));
				   });
		}

	} // namespace

	std::string setWorkPriorityNamed(
		ecs::World& world, const assets::EntryLibrary& library, const std::string& colonist, const std::string& row, const std::string& setting
	) {
		ecs::EntityID column = ecs::kEveryone;
		if (colonist != "everyone") {
			const auto id = wholeNumber<ecs::EntityID>(colonist);
			if (!id.has_value() || !world.isAlive(*id) || !ecs::isColonyMember(world, *id)) {
				return "work-priority: no colony member #" + colonist + " (an id, or everyone)";
			}
			column = *id;
		}
		const auto handle = library.findWorkRow(row);
		if (!handle.valid()) {
			std::string known;
			for (const assets::WorkRow& each : library.workRows) {
				known += (known.empty() ? "" : ", ") + each.id;
			}
			return "work-priority: no row '" + row + "' (" + known + ")";
		}
		if (setting == "inherit") {
			ecs::clearWorkPriority(world, library.workRows, column, handle);
			return {};
		}
		std::optional<ecs::WorkPrioritySetting> cell;
		if (setting == "forbid") {
			cell = ecs::kWorkForbidden;
		} else if (setting == "on") {
			cell = ecs::workPriorityOn();
		} else if (const auto level = wholeNumber<int>(setting); level.has_value() && *level >= 1 && *level <= assets::kLowestWorkLevel) {
			cell = ecs::workPriorityAt(*level);
		}
		if (!cell.has_value()) {
			return "work-priority: set= is 1 to " + std::to_string(assets::kLowestWorkLevel) + ", on, forbid, or inherit, not '" + setting + "'";
		}
		ecs::setWorkPriority(world, library.workRows, column, handle, *cell);
		return {};
	}

	std::string workPrioritiesJson(const ecs::World& world, const assets::EntryLibrary& library) {
		std::ostringstream out;
		out << "{\"revision\":" << ecs::workPrioritiesRevision(world) << ",\"rows\":[";
		for (std::size_t row = 0; row < library.workRows.size(); ++row) {
			const assets::WorkRow& each = library.workRows[row];
			out << (row > 0 ? "," : "") << "{\"id\":\"" << jsonEscape(each.id) << "\",\"label\":\"" << jsonEscape(each.label)
				<< "\",\"depth\":" << each.depth << "}";
		}
		out << "],\"columns\":[{\"colonist\":\"everyone\",\"name\":\"Everyone\"," << columnJson(world, library, ecs::kEveryone)
			<< ",\"shared\":" << rowsJson(library, [&](assets::EntryHandle<assets::WorkRow> row) {
				   const auto shared = ecs::sharedWorkPriority(world, library.workRows, row);
				   return std::optional(shared.has_value() ? cellJson(*shared) : std::string("\"mixed\""));
			   })
			<< "}";
		world.visitEach<ecs::Colonist>([&](ecs::EntityID entity, const ecs::Colonist& colonist) {
			if (ecs::isColonyMember(world, entity)) {
				out << ",{\"colonist\":" << static_cast<unsigned long long>(entity) << ",\"name\":\"" << jsonEscape(colonist.name) << "\","
					<< columnJson(world, library, entity) << "}";
			}
			return true;
		});
		out << "]}";
		return out.str();
	}

} // namespace world_sim
