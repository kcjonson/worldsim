#include "scenes/game/dev/FoundationModifyCommand.h"

#include "scenes/game/dev/DevJson.h"

#include <cstdlib>
#include <sstream>

namespace world_sim {

	namespace {

		std::string param(const std::map<std::string, std::string>& params, const std::string& key) {
			const auto found = params.find(key);
			return found != params.end() ? found->second : std::string{};
		}

	} // namespace

	std::optional<FoundationModifyCommand>
	parseFoundationModifyCommand(const std::map<std::string, std::string>& params, const EntityPlace& entityPlace, std::string& error) {
		FoundationModifyCommand command;
		const std::string		id = param(params, "id");
		char*					end = nullptr;
		command.target = static_cast<construction::FoundationId>(std::strtoull(id.c_str(), &end, 10));
		if (id.empty() || *end != '\0' || command.target == construction::kInvalidFoundation) {
			error = "foundation-modify: id must be a foundation id";
			return std::nullopt;
		}
		DevPoints chain = parseDevPoints(param(params, "pts"), entityPlace);
		if (!chain.error.empty()) {
			error = "foundation-modify: " + chain.error;
			return std::nullopt;
		}
		for (const world::WorldPoint point : chain.points) {
			command.chain.push_back(playFrameVec(point));
		}
		if (std::string refusal = pointCountRefusal("foundation-modify", 2, command.chain.size()); !refusal.empty()) {
			error = std::move(refusal);
			return std::nullopt;
		}
		const std::string subtract = param(params, "subtract");
		if (!subtract.empty() && subtract != "0" && subtract != "1") {
			error = "foundation-modify: subtract must be 0 or 1";
			return std::nullopt;
		}
		command.subtract = subtract == "1";
		return command;
	}

	std::string foundationModifyJson(const DrawingSystem::FoundationModifyOutcome& outcome, bool subtract) {
		std::ostringstream json;
		json << "{\"status\":\"" << (outcome.ok ? "ok" : "rejected")
			 << "\",\"verb\":\"foundation-modify\",\"subtract\":" << (subtract ? "true" : "false") << ",\"reason\":\""
			 << jsonEscape(outcome.reason) << "\",\"target\":" << outcome.target << ",\"extension\":" << outcome.extension
			 << ",\"removal\":" << outcome.removal << ",\"entity\":" << outcome.entity
			 << ",\"area\":" << jsonNumber(static_cast<double>(outcome.areaSquareMeters)) << "}";
		return json.str();
	}

} // namespace world_sim
