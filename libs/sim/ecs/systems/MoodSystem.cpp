#include "MoodSystem.h"

#include "../ColonyMembership.h"
#include "../World.h"
#include "../components/Thoughts.h"
#include "TimeSystem.h"

#include <algorithm>

namespace ecs {

	MoodSystem::MoodSystem(const assets::MoodConfig& moodConfig)
		: config(moodConfig) {}

	void MoodSystem::update(float /*deltaTime*/) {
		const double currentTime = now();
		double		 memberMood = 0.0;
		std::size_t	 members = 0;
		for (auto [colonist, needs] : world->view<NeedsComponent>()) {
			Mood* mood = world->getComponent<Mood>(colonist);
			if (mood == nullptr) {
				mood = &startMood(colonist);
			} else {
				refreshTarget(colonist, needs, *mood);
				const auto	elapsedGameHours = static_cast<float>((currentTime - mood->easedAt) / kSimulationSecondsPerGameHour);
				const float largestStep = config.pointsPerGameHour() * elapsedGameHours;
				mood->value += std::clamp(mood->target - mood->value, -largestStep, largestStep);
				mood->easedAt = currentTime;
			}
			if (isColonyMember(*world, colonist)) {
				memberMood += mood->value;
				++members;
			}
		}
		averageMemberMood = members > 0 ? std::optional<float>(static_cast<float>(memberMood / static_cast<double>(members))) : std::nullopt;
	}

	Mood& MoodSystem::startMood(EntityID colonist) {
		Mood& mood = world->addComponent<Mood>(colonist);
		refreshTarget(colonist, *world->getComponent<NeedsComponent>(colonist), mood);
		mood.value = mood.target;
		mood.easedAt = now();
		return mood;
	}

	void MoodSystem::refreshTarget(EntityID colonist, const NeedsComponent& needs, Mood& mood) const {
		mood.needContributions = needMoodContributions(needs, config.needPenaltyCurve());
		float unclampedTarget = needsScore(mood.needContributions);

		mood.thoughtContributions.clear();
		if (const Thoughts* thoughts = world->getComponent<Thoughts>(colonist); thoughts != nullptr) {
			forEachHeldThought(*thoughts, [&mood, &unclampedTarget](const Thought& thought) {
				const float amount = heldMoodAmount(thought);
				mood.thoughtContributions.push_back({.thought = thought.id, .amount = amount});
				unclampedTarget += amount;
			});
		}

		mood.target = std::clamp(unclampedTarget, 0.0F, kFullMood);
		mood.cause = largestNegativeContributor(mood);
	}

	double MoodSystem::now() const {
		return world->getSystem<TimeSystem>().simulationSeconds();
	}

} // namespace ecs
