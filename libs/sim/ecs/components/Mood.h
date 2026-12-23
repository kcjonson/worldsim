#pragma once

// A colonist's mood, 0 to 100, and what it is made of. MoodSystem is the only writer.
// See /docs/design/game-systems/colonists/mood.md.

#include "Needs.h"
#include "Thoughts.h"

#include <assets/MoodConfig.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace ecs {

	/// The top of the mood scale. A target before clamping is this plus every contribution.
	inline constexpr float kFullMood = 100.0F;

	/// A signed mood amount for each slot of a creature's need list.
	using NeedContributions = std::array<float, kNeedCapacity>;

	enum class MoodCauseKind : uint8_t {
		None,
		Need,
		Thought
	};

	/// The single largest negative contributor to a colonist's target mood.
	struct MoodCause {
		MoodCauseKind kind = MoodCauseKind::None;
		/// Set when kind is Need: its slot in the colonist's need list.
		uint8_t		  needSlot = 0;
		/// Set when kind is Thought; the id in the colonist's Thoughts record.
		ThoughtId	  thought = 0;

		bool operator==(const MoodCause& other) const = default;
	};

	struct MoodThoughtContribution {
		ThoughtId thought = 0;
		float	  amount = 0.0F;
	};

	struct Mood {
		float	  value = 0.0F;
		float	  target = 0.0F;
		MoodCause cause{};
		/// Each need's signed mood points by slot, -cost x penalty: zero for a met need, negative below, and zero past
		/// the colonist's last need.
		NeedContributions					 needContributions{};
		/// Each held thought's signed mood effect, in arrival order.
		std::vector<MoodThoughtContribution> thoughtContributions{};
		/// The game time (TimeSystem::simulationSeconds) mood last eased to.
		double								 easedAt = 0.0;
		/// The band he is in, by its place in the mood config's bands, 0 the highest: held at its edges
		/// (MoodConfig::heldBandIndex), so it is what names his mood wherever it is shown, not the number's own band.
		std::size_t band = 0;
		/// The band his last band toast announced, and when (TimeSystem::simulationSeconds); none announced yet.
		std::size_t toastedBand = 0;
		double		toastedAt = -std::numeric_limits<double>::infinity();
	};

	/// A need's penalty, 0 to 1, from its value on the config's curve.
	[[nodiscard]] float needPenalty(float value, const assets::NeedPenaltyCurve& curve);

	/// Each need's signed mood contribution: -moodCost x penalty.
	[[nodiscard]] NeedContributions needMoodContributions(const NeedsComponent& needs, const assets::NeedPenaltyCurve& curve);

	/// kFullMood plus every need's contribution, never below 0.
	[[nodiscard]] float needsScore(const NeedContributions& needContributions);

	/// The largest negative contribution among the needs and the held thoughts; needs before thoughts,
	/// then in order, on a tie. None when nothing is negative.
	[[nodiscard]] MoodCause largestNegativeContributor(const Mood& mood);

} // namespace ecs
