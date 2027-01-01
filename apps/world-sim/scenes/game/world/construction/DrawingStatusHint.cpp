#include "scenes/game/world/construction/DrawingStatusHint.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace world_sim {

	StatusHint statusHint(const DrawingStatus& status) {
		StatusHint hint{.text = "Ready", .tone = StatusHintTone::Ok};
		if (status.opening) {
			if (status.valid) {
				hint.text = "Click a wall to place";
			} else {
				// No wall in range is pending (move onto a wall); a wall in range that fails the
				// placement gate is blocked.
				const bool blocked = !status.message.empty() && status.message != "no wall in range";
				hint.tone = blocked ? StatusHintTone::Crit : StatusHintTone::Warn;
				hint.text = status.message.empty() ? "Hover a wall" : status.message;
			}
		} else if (status.wall) {
			if (status.pointCount == 0) {
				hint.tone = StatusHintTone::Warn;
				hint.text = "Click a foundation to start";
			} else {
				hint.text = "Right-click / Enter to finish";
			}
			if (!status.valid && !status.message.empty()) {
				hint.tone = StatusHintTone::Crit;
				hint.text = status.message;
			}
		} else if (status.mode && status.use == AreaUse::Field) {
			if (!status.valid && !status.message.empty()) {
				hint.tone = StatusHintTone::Crit;
				hint.text = status.message;
			} else if (!status.clears.empty()) {
				hint.tone = StatusHintTone::Warn;
				hint.text = "Clears " + status.clears;
			} else if (status.mode == assets::DrawingMode::Paint && status.areaSquareMeters == 0.0F) {
				hint.text = "Drag to paint";
			}
		} else if (status.mode == assets::DrawingMode::Rectangle) {
			hint.text = status.pointCount == 0 ? "Click or drag from a corner" : "Click the opposite corner";
			if (!status.valid && !status.message.empty()) {
				hint.tone = StatusHintTone::Crit;
				hint.text = status.message;
			}
		} else if (status.modify) {
			// The chain starts on the edge, takes points off it, and ends on the edge again.
			if (status.pointCount == 0) {
				hint.text = "Start on the foundation's edge";
			} else if (status.pointCount == 1 && !status.modifySubtract) {
				hint.text = "Ctrl to subtract";
			} else {
				hint.text = "Click the edge to finish";
			}
			if (!status.valid && !status.message.empty()) {
				hint.tone = StatusHintTone::Crit;
				hint.text = status.message;
			} else if (!status.modifyTakes.empty()) {
				hint.tone = StatusHintTone::Warn;
				hint.text = status.modifyTakes;
			}
		} else {
			if (status.pointCount > 0 && status.pointCount < 3) {
				hint.tone = StatusHintTone::Warn;
				hint.text = "Keep placing points";
			}
			if (!status.valid && !status.message.empty()) {
				hint.tone = StatusHintTone::Crit;
				hint.text = status.message;
			} else if (status.finishesOnEdge) {
				hint.tone = StatusHintTone::Ok;
				hint.text = "Click the edge to finish";
			} else if (status.valid && status.pointCount >= 3) {
				hint.tone = StatusHintTone::Ok;
				hint.text = "Click origin to close";
			}
		}
		return hint;
	}

	namespace {
		// The opening type's name as the panel shows it ("Door", "SlidingDoor", "XLDoor"), in lower-case words
		// for a count in a sentence ("door", "sliding door", "xl door"). A word starts at a capital that follows
		// a lower-case letter or comes before one.
		std::string openingTypeWords(const std::string& typeName) {
			const auto isUpper = [&typeName](std::size_t index) {
				return index < typeName.size() && std::isupper(static_cast<unsigned char>(typeName[index])) != 0;
			};
			const auto isLower = [&typeName](std::size_t index) {
				return index < typeName.size() && std::islower(static_cast<unsigned char>(typeName[index])) != 0;
			};
			std::string words;
			for (std::size_t index = 0; index < typeName.size(); ++index) {
				if (index > 0 && isUpper(index) && (isLower(index - 1) || (isUpper(index - 1) && isLower(index + 1)))) {
					words += ' ';
				}
				words += static_cast<char>(std::tolower(static_cast<unsigned char>(typeName[index])));
			}
			return words;
		}

		std::string counted(std::size_t count, const std::string& noun) {
			return std::to_string(count) + " " + noun + (count == 1 ? "" : "s");
		}

		struct Taken {
			std::size_t						   walls = 0;
			std::map<std::string, std::size_t> openingsByType;
		};

		// "2 wall segments, 1 door": the walls under `wallNoun`, then the openings by type in the order of their names.
		std::string listed(const Taken& taken, const std::string& wallNoun) {
			std::string text;
			if (taken.walls > 0) {
				text = counted(taken.walls, wallNoun);
			}
			for (const auto& [type, count] : taken.openingsByType) {
				text += (text.empty() ? "" : ", ") + counted(count, type);
			}
			return text;
		}
	} // namespace

	std::string wallsStandingText(const std::vector<construction::SegmentId>& walls, const construction::ConstructionWorld& world) {
		Taken standing{.walls = walls.size()};
		for (const construction::Opening& opening : world.openings()) {
			if (std::find(walls.begin(), walls.end(), opening.segment) != walls.end()) {
				++standing.openingsByType[openingTypeWords(opening.type)];
			}
		}
		return listed(standing, "wall");
	}

	std::string builtOpeningsText(const std::vector<construction::SegmentId>& walls, const construction::ConstructionWorld& world) {
		Taken built;
		for (const construction::Opening& opening : world.openings()) {
			if (opening.state == construction::FoundationState::Built && std::find(walls.begin(), walls.end(), opening.segment) != walls.end()) {
				++built.openingsByType[openingTypeWords(opening.type)];
			}
		}
		return listed(built, "wall");
	}

	std::string cutTakesText(const construction::FoundationModifyResult& result, const construction::ConstructionWorld& world) {
		if (!result.subtract || result.takenWalls.empty()) {
			return {};
		}
		// What is built comes down as demolition work; what is not is cancelled.
		Taken demolished;
		Taken cancelled;
		for (const construction::SegmentId id : result.takenWalls) {
			const construction::WallSegment* wall = world.getSegment(id);
			++(wall != nullptr && construction::isBuilt(*wall) ? demolished : cancelled).walls;
		}
		for (const construction::OpeningId id : result.takenOpenings) {
			if (const construction::Opening* opening = world.getOpening(id)) {
				Taken& taken = opening->state == construction::FoundationState::Built ? demolished : cancelled;
				++taken.openingsByType[openingTypeWords(opening->type)];
			}
		}
		const std::string demolishes = listed(demolished, "wall segment");
		const std::string cancels = listed(cancelled, "wall blueprint");
		if (demolishes.empty()) {
			return "Cancels " + cancels;
		}
		return "Demolishes " + demolishes + (cancels.empty() ? "" : "; cancels " + cancels);
	}

} // namespace world_sim
