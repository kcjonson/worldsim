#include "MoodPosture.h"

#include "ecs/ThoughtTypes.h"
#include "ecs/components/Posture.h"
#include "ecs/components/Thoughts.h"
#include "ecs/systems/TimeSystem.h"

#include <algorithm>
#include <optional>
#include <ranges>

namespace ecs {

	bool feltLately(const PostureFacts& facts, std::string_view feeling, float withinGameMinutes) {
		if (facts.thoughts == nullptr || facts.thoughtTypes == nullptr) {
			return false;
		}
		const std::optional<FeelingId> felt = facts.thoughtTypes->findFeeling(feeling);
		if (!felt.has_value()) {
			return false;
		}
		const double since = facts.now - static_cast<double>(withinGameMinutes) * kSimulationSecondsPerGameMinute;
		// The record is in order of first arrival, so the lately arrived are its last; only a held thought is repeated.
		for (const Thought& thought : facts.thoughts->record | std::views::reverse) {
			if (thought.arrivedAt < since) {
				break;
			}
			if (thought.feeling == *felt) {
				return true;
			}
		}
		return std::ranges::any_of(facts.thoughts->heldIds, [&](ThoughtId id) {
			const Thought* held = findThought(*facts.thoughts, id);
			return held->feeling == *felt && held->lastRepeatedAt >= since;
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
		const auto matching = std::ranges::find_if(figure.postureRules, [&](const assets::PostureRuleDef& rule) {
			return (!rule.asleep.has_value() || *rule.asleep == facts.asleep) && (!rule.episode.has_value() || *rule.episode == facts.episode) &&
				   (rule.band.empty() || rule.band == facts.band) &&
				   (rule.feeling.empty() || feltLately(facts, rule.feeling, rule.withinGameMinutes));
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
