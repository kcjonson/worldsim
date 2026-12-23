#include "MoodSystem.h"

#include "../ColonyMembership.h"
#include "../NeedLevels.h"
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
			if (!needs.list()->mood) {
				continue;
			}
			Mood* mood = world->getComponent<Mood>(colonist);
			if (mood == nullptr) {
				mood = &startMood(colonist);
			} else {
				refreshTarget(colonist, needs, *mood);
				const auto	elapsedGameHours = static_cast<float>((currentTime - mood->easedAt) / kSimulationSecondsPerGameHour);
				const float largestStep = config.pointsPerGameHour() * elapsedGameHours;
				mood->value += std::clamp(mood->target - mood->value, -largestStep, largestStep);
				mood->easedAt = currentTime;
				settleBand(colonist, *mood);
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
		// He starts where he is: arriving low is no drop.
		if (!config.bands().empty()) {
			mood.band = config.bandIndexFor(mood.value);
		}
		return mood;
	}

	void MoodSystem::settleBand(EntityID colonist, Mood& mood) {
		if (config.bands().empty()) {
			return;
		}
		const std::size_t band = config.heldBandIndex(mood.value, mood.band);
		const bool		  dropped = band > mood.band;
		mood.band = band;
		const assets::MoodBand& reached = config.bands()[band];
		if (!dropped || reached.toast == assets::ToastLevel::None || !isColonyMember(*world, colonist)) {
			return;
		}
		// One hovering at a band's edge is told once in a while; a drop past the band last announced is news at once.
		const double moment = now();
		const bool	 quiet = moment - mood.toastedAt < static_cast<double>(config.bandQuietGameHours()) * kSimulationSecondsPerGameHour;
		if (quiet && band <= mood.toastedBand) {
			return;
		}
		mood.toastedBand = band;
		mood.toastedAt = moment;
		if (onBandDrop) {
			onBandDrop(colonist, reached);
		}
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
