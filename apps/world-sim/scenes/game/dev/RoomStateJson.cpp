#include "scenes/game/dev/RoomStateJson.h"

#include "scenes/game/dev/DevJson.h"

#include <algorithm>
#include <sstream>

namespace world_sim {

	std::string roomStateJson(
		const std::vector<ecs::RoomDetectionSystem::RoomRecord>& rooms,
		const worldview::RoomFillCache&							 fills,
		const worldview::RoomShadeRenderer&						 shade
	) {
		std::ostringstream out;
		out << "{\"drawnCount\":" << shade.lastFrame().size() << ",\"rooms\":[";
		const char* separator = "";
		for (const auto& room : rooms) {
			const worldview::RoomFill* fill = fills.find(room.roomId);
			const bool				   tessellated = fill != nullptr && !fill->mesh.indices.empty();
			const auto				   drawn = std::find_if(shade.lastFrame().begin(), shade.lastFrame().end(), [&room](const auto& entry) {
				return entry.roomId == room.roomId;
			});
			const bool				   wasDrawn = drawn != shade.lastFrame().end();
			out << separator << "{\"id\":" << room.roomId << ",\"name\":\"" << jsonEscape(room.name) << "\",\"area\":" << jsonNumber(room.area)
				<< ",\"holeCount\":" << room.holes.size() << ",\"tessellated\":" << (tessellated ? "true" : "false")
				<< ",\"fillArea\":" << jsonNumber(tessellated ? worldview::fillAreaSquareMeters(*fill) : 0.0)
				<< ",\"shadeAlpha\":" << (wasDrawn ? jsonNumber(drawn->alpha) : "null") << ",\"drawn\":" << (wasDrawn ? "true" : "false") << "}";
			separator = ",";
		}
		out << "]}";
		return out.str();
	}

} // namespace world_sim
