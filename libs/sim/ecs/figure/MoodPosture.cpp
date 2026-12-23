#include "MoodPosture.h"

#include "ecs/ThoughtTypes.h"
#include "ecs/components/Posture.h"
#include "ecs/components/Thoughts.h"
#include "ecs/systems/TimeSystem.h"

#include <algorithm>
#include <optional>
#include <ranges>

namespace ecs {

	std::vector<std::optional<FeelingId>> rowFeelings(const assets::FigureDef& figure, const ThoughtTypes& thoughtTypes) {
		std::vector<std::optional<FeelingId>> feelings;
		feelings.reserve(figure.postureRules.size());
		for (const assets::PostureRuleDef& rule : figure.postureRules) {
			feelings.push_back(rule.feeling.empty() ? std::nullopt : thoughtTypes.findFeeling(rule.feeling));
		}
		return feelings;
	}

	bool feltLately(const Thoughts& thoughts, FeelingId feeling, float withinGameMinutes, double now) {
		const double since = now - static_cast<double>(withinGameMinutes) * kSimulationSecondsPerGameMinute;
		// The record is in order of first arrival, so the lately arrived are its last; only a held thought is repeated.
		for (const Thought& thought : thoughts.record | std::views::reverse) {
			if (thought.arrivedAt < since) {
				break;
			}
			if (thought.feeling == feeling) {
				return true;
			}
		}
		return std::ranges::any_of(thoughts.heldIds, [&](ThoughtId id) {
			const Thought* held = findThought(thoughts, id);
			return held->feeling == feeling && held->lastRepeatedAt >= since;
		});
	}

	std::vector<std::string> postureFeelingProblems(std::string_view defName, const assets::FigureDef& figure, const ThoughtTypes& thoughtTypes) {
		std::vector<std::string> problems;
		for (const assets::PostureRuleDef& rule : figure.postureRules) {
			if (!rule.feeling.empty() && !thoughtTypes.findFeeling(rule.feeling).has_value()) {
				problems.push_back("[" + std::string(defName) + "] <postures>: <when feeling=\"" + rule.feeling + "\"> names no feeling, so it never matches");
			}
		}
		return problems;
	}

	const assets::PostureDef* postureFor(const assets::FigureDef& figure, const PostureFacts& facts) {
		const auto felt = [&](const assets::PostureRuleDef& rule) {
			const auto row = static_cast<size_t>(&rule - figure.postureRules.data());
			return facts.thoughts != nullptr && row < facts.rowFeelings.size() && facts.rowFeelings[row].has_value() &&
				   feltLately(*facts.thoughts, *facts.rowFeelings[row], rule.withinGameMinutes, facts.now);
		};
		const auto matching = std::ranges::find_if(figure.postureRules, [&](const assets::PostureRuleDef& rule) {
			return (!rule.asleep.has_value() || *rule.asleep == facts.asleep) && (!rule.episode.has_value() || *rule.episode == facts.episode) &&
				   (rule.band.empty() || rule.band == facts.band) && (rule.feeling.empty() || felt(rule));
		});
		return matching == figure.postureRules.end() || matching->posture.empty() ? nullptr : figure.posture(matching->posture);
	}

	void settlePosture(const assets::FigureDef& figure, const PostureFacts& facts, Posture& posture) {
		if (posture.forced.has_value() && figure.posture(*posture.forced) == nullptr) {
			posture.forced.reset();
		}
		const assets::PostureDef* held = posture.forced.has_value() ? figure.posture(*posture.forced) : postureFor(figure, facts);
		if (held == nullptr) {
			posture.name.clear();
		} else if (posture.name != held->name) {
			posture.name = held->name;
		}
	}

} // namespace ecs
