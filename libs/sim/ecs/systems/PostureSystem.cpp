#include "PostureSystem.h"

#include "../World.h"
#include "../components/Action.h"
#include "../components/Appearance.h"
#include "../components/LowMood.h"
#include "../components/Mood.h"
#include "../components/Posture.h"
#include "../figure/MoodPosture.h"

#include <assets/AssetRegistry.h>
#include <assets/MoodConfig.h>

namespace ecs {

	PostureSystem::PostureSystem(const assets::MoodConfig& moodConfig)
		: config(moodConfig) {}

	void PostureSystem::update(float /*deltaTime*/) {
		moody.clear();
		for (auto [entity, mood] : world->view<Mood>()) {
			moody.push_back(entity);
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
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
			const auto* action = world->getComponent<Action>(entity);
			settlePosture(
				*def->figure, config,
				{.asleep = action != nullptr && action->asleep(), .episode = world->hasComponent<LowMoodEpisode>(entity), .mood = world->getComponent<Mood>(entity)->value},
				*posture
			);
		}
	}

} // namespace ecs
