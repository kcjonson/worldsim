#pragma once

// MoodSystem: every colonist's target mood (the needs score plus their held thoughts' mood effects,
// clamped 0 to 100), the mood that follows it on the game clock, and the mood cause.
// See /docs/design/game-systems/colonists/mood.md.

#include "../EntityID.h"
#include "../ISystem.h"
#include "../components/Mood.h"

#include <assets/MoodConfig.h>

#include <functional>
#include <optional>

namespace ecs {

	/// Priority 12: after ThoughtSystem, so the target counts this update's held thoughts.
	class MoodSystem : public ISystem {
	  public:
		explicit MoodSystem(const assets::MoodConfig& moodConfig);

		void update(float deltaTime) override;

		/// Gives a colonist with needs its Mood, at its target now. Spawning calls this; update calls it
		/// for a colonist that has none.
		Mood& startMood(EntityID colonist);

		[[nodiscard]] int		  priority() const override { return 12; }
		[[nodiscard]] const char* name() const override { return "Mood"; }

		/// The colony members' average mood as of the last update (colony_mood); none with no member.
		[[nodiscard]] std::optional<float> colonyMood() const { return averageMemberMood; }

		/// Told once each time a colony member's mood drops into a band that raises a toast (MoodBand::toast) from a higher
		/// band; staying in it, or rising, tells nothing. Unwired, nobody is told.
		using BandDropCallback = std::function<void(EntityID colonist, const assets::MoodBand& band)>;
		void setBandDropCallback(BandDropCallback callback) { onBandDrop = std::move(callback); }

	  private:
		/// Sets the contributions, target, and cause from the colonist's needs and held thoughts.
		void refreshTarget(EntityID colonist, const NeedsComponent& needs, Mood& mood) const;
		[[nodiscard]] double now() const;

		/// His band now, and a drop into a band that toasts told to onBandDrop.
		void settleBand(EntityID colonist, Mood& mood);

		const assets::MoodConfig& config;
		std::optional<float>	  averageMemberMood;
		BandDropCallback		  onBandDrop;
	};

} // namespace ecs
