#include "MoodPosture.h"

#include "ecs/World.h"
#include "ecs/components/Action.h"
#include "ecs/components/AnimationState.h"
#include "ecs/components/LowMood.h"
#include "ecs/components/Mood.h"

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

	const assets::PostureDef* heldPosture(const World& world, EntityID entity, const assets::FigureDef& figure, AnimationState& animation) {
		const assets::PostureDef* posture = nullptr;
		if (animation.forcedPosture.has_value()) {
			posture = figure.posture(*animation.forcedPosture);
		} else {
			const auto*				  action = world.getComponent<Action>(entity);
			const assets::MoodConfig& config = assets::MoodConfig::Get();
			PostureFacts			  facts{.asleep = action != nullptr && action->asleep(), .episode = world.hasComponent<LowMoodEpisode>(entity)};
			if (const auto* mood = world.getComponent<Mood>(entity); mood != nullptr && !config.bands().empty()) {
				animation.postureBand = steadyBand(config, mood->value, animation.postureBand);
				facts.band = config.bands()[*animation.postureBand].name;
			}
			posture = postureFor(figure, facts);
		}
		if (posture == nullptr) {
			animation.posture.clear();
		} else if (animation.posture != posture->name) {
			animation.posture = posture->name;
		}
		return posture;
	}

} // namespace ecs
