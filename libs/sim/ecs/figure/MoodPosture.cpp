#include "MoodPosture.h"

#include "ecs/components/Posture.h"

#include <assets/MoodConfig.h>

#include <algorithm>

namespace ecs {

	std::size_t steadyBand(const assets::MoodConfig& config, float mood, std::optional<std::size_t> held) {
		const std::size_t band = config.bandIndexFor(mood);
		if (!held.has_value()) {
			return band;
		}
		// Bands run from the highest mood down, so a higher mood is a lower index.
		const std::size_t best = config.bandIndexFor(mood + kPostureBandMargin);
		const std::size_t worst = config.bandIndexFor(mood - kPostureBandMargin);
		return *held >= best && *held <= worst ? *held : band;
	}

	const assets::PostureDef* postureFor(const assets::FigureDef& figure, const PostureFacts& facts) {
		const auto matching = std::ranges::find_if(figure.postureRules, [&](const assets::PostureRuleDef& rule) {
			return (!rule.asleep.has_value() || *rule.asleep == facts.asleep) && (!rule.episode.has_value() || *rule.episode == facts.episode) &&
				   (rule.band.empty() || rule.band == facts.band);
		});
		return matching == figure.postureRules.end() || matching->posture.empty() ? nullptr : figure.posture(matching->posture);
	}

	void settlePosture(const assets::FigureDef& figure, const assets::MoodConfig& config, const PostureMoment& moment, Posture& posture) {
		if (posture.forced.has_value() && figure.posture(*posture.forced) == nullptr) {
			posture.forced.reset();
		}
		const assets::PostureDef* held = nullptr;
		if (!config.bands().empty()) {
			posture.band = steadyBand(config, moment.mood, posture.band);
		}
		if (posture.forced.has_value()) {
			held = figure.posture(*posture.forced);
		} else if (posture.band.has_value()) {
			held = postureFor(figure, {.asleep = moment.asleep, .episode = moment.episode, .band = config.bands()[*posture.band].name});
		}
		if (held == nullptr) {
			posture.name.clear();
		} else if (posture.name != held->name) {
			posture.name = held->name;
		}
	}

} // namespace ecs
