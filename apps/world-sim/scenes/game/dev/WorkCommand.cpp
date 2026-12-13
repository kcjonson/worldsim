#include "scenes/game/dev/WorkCommand.h"

#include <cstdlib>

namespace world_sim {

	WorkAnswer parseWorkCommand(const std::string& done, const std::string& down) {
		char*		end = nullptr;
		const float share = std::strtof(done.c_str(), &end);
		if (done.empty() || *end != '\0' || !(share >= 0.0F && share < 1.0F)) {
			return {.refusal = "work: done=<share> is from 0 to under 1 (complete builds a blueprint)"};
		}
		if (!down.empty() && down != "0" && down != "1") {
			return {.refusal = "work: down='" + down + "' is not 0 or 1 (1 orders a blueprint taken down again)"};
		}
		return {.done = share, .down = down == "1"};
	}

} // namespace world_sim
