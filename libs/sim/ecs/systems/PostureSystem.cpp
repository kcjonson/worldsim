#include "PostureSystem.h"

#include "../World.h"
#include "../components/Action.h"
#include "../components/Appearance.h"
#include "../components/LowMood.h"
#include "../components/Mood.h"
#include "../components/Posture.h"
#include "../components/Thoughts.h"
#include "../figure/MoodPosture.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/MoodConfig.h>

#include <algorithm>
#include <span>
#include <string_view>

namespace ecs {

	PostureSystem::PostureSystem(const assets::MoodConfig& moodConfig)
		: config(moodConfig) {}

	const std::vector<std::optional<FeelingId>>&
	PostureSystem::rowFeelingsOf(const std::shared_ptr<const assets::FigureDef>& figure, const ThoughtTypes& types) {
		const auto found = std::ranges::find(resolved, figure, &Resolved::figure);
		if (found != resolved.end()) {
			return found->rowFeelings;
		}
		// A figure only this list holds has been reloaded.
		std::erase_if(resolved, [](const Resolved& gone) { return gone.figure.use_count() == 1; });
		return resolved.emplace_back(Resolved{.figure = figure, .rowFeelings = rowFeelings(*figure, types)}).rowFeelings;
	}

	void PostureSystem::update(float /*deltaTime*/) {
		moody.clear();
		for (auto [entity, mood] : world->view<Mood>()) {
			moody.push_back(entity);
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const auto*					 thoughtSystem = world->tryGetSystem<ThoughtSystem>();
		const auto*					 time = world->tryGetSystem<TimeSystem>();
		for (const EntityID entity : moody) {
			const auto*					   appearance = world->getComponent<Appearance>(entity);
			const assets::AssetDefinition* def = appearance != nullptr ? registry.getDefinition(appearance->defName) : nullptr;
			if (def == nullptr || def->figure == nullptr) {
				continue;
			}
			Posture* posture = world->getComponent<Posture>(entity);
			if (posture == nullptr) {
				posture = &world->addComponent<Posture>(entity);
			}
			const auto*		  action = world->getComponent<Action>(entity);
			const std::size_t band = world->getComponent<Mood>(entity)->band;
			settlePosture(
				*def->figure,
				{.asleep = action != nullptr && action->asleep(),
				 .episode = world->hasComponent<LowMoodEpisode>(entity),
				 .band = band < config.bands().size() ? std::string_view(config.bands()[band].name) : std::string_view(),
				 .thoughts = world->getComponent<Thoughts>(entity),
				 .rowFeelings = thoughtSystem != nullptr ? std::span<const std::optional<FeelingId>>(rowFeelingsOf(def->figure, thoughtSystem->types()))
														 : std::span<const std::optional<FeelingId>>(),
				 .now = time != nullptr ? time->simulationSeconds() : 0.0},
				*posture
			);
		}
	}

} // namespace ecs
