#include "MarkOrder.h"

#include <cctype>

namespace world_sim {

	std::optional<MarkButton> markButton(const assets::MarkEntry* kind, const ecs::Mark* mark) {
		if (kind == nullptr) {
			return std::nullopt;
		}
		if (mark == nullptr) {
			return MarkButton{.label = kind->label};
		}
		if (mark->owner != ecs::MarkOwner::Player) {
			return std::nullopt;
		}
		std::string lowered = kind->label;
		if (!lowered.empty()) {
			lowered[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(lowered[0])));
		}
		return MarkButton{.label = "Cancel " + lowered, .cancels = true};
	}

	bool toggleMark(ecs::MarkRegistry& marks, const ToggleMarkArgs& args) {
		const ecs::PlaceKey target = ecs::placeKey(args.point, args.defNameId);
		if (const ecs::Mark* existing = marks.find(target); existing != nullptr) {
			if (existing->owner == ecs::MarkOwner::Player) {
				marks.unmark(target);
				return false;
			}
			return true;
		}
		marks.mark(args.kind, args.defNameId, args.point, args.now);
		return true;
	}

} // namespace world_sim
