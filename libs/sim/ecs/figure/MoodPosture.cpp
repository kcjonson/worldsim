#include "MoodPosture.h"

#include "ecs/components/Posture.h"

#include <algorithm>

namespace ecs {

	const assets::PostureDef* postureFor(const assets::FigureDef& figure, const PostureFacts& facts) {
		const auto matching = std::ranges::find_if(figure.postureRules, [&](const assets::PostureRuleDef& rule) {
			return (!rule.asleep.has_value() || *rule.asleep == facts.asleep) && (!rule.episode.has_value() || *rule.episode == facts.episode) &&
				   (rule.band.empty() || rule.band == facts.band);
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
