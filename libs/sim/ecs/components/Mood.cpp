#include "Mood.h"

#include <algorithm>

namespace ecs {

	float needPenalty(float value, const assets::NeedPenaltyCurve& curve) {
		if (value >= curve.comfortable) {
			return 0.0F;
		}
		if (value >= curve.warning) {
			const float intoMild = (curve.comfortable - value) / (curve.comfortable - curve.warning);
			return intoMild * curve.penaltyAtWarning;
		}
		const float intoSteep = (curve.warning - std::max(value, 0.0F)) / curve.warning;
		return curve.penaltyAtWarning + intoSteep * (1.0F - curve.penaltyAtWarning);
	}

	NeedContributions needMoodContributions(const NeedsComponent& needs, const assets::NeedPenaltyCurve& curve) {
		NeedContributions			 contributions{};
		const std::span<const Need> all = needs.all();
		for (size_t slot = 0; slot < all.size(); ++slot) {
			contributions[slot] = -all[slot].moodCost * needPenalty(all[slot].value, curve);
		}
		return contributions;
	}

	float needsScore(const NeedContributions& needContributions) {
		float score = kFullMood;
		for (const float contribution : needContributions) {
			score += contribution;
		}
		return std::max(score, 0.0F);
	}

	MoodCause largestNegativeContributor(const Mood& mood) {
		MoodCause cause{};
		float	  largest = 0.0F;
		for (size_t slot = 0; slot < mood.needContributions.size(); ++slot) {
			if (mood.needContributions[slot] < largest) {
				largest = mood.needContributions[slot];
				cause = {.kind = MoodCauseKind::Need, .needSlot = static_cast<uint8_t>(slot)};
			}
		}
		for (const MoodThoughtContribution& contribution : mood.thoughtContributions) {
			if (contribution.amount < largest) {
				largest = contribution.amount;
				cause = {.kind = MoodCauseKind::Thought, .thought = contribution.thought};
			}
		}
		return cause;
	}

} // namespace ecs
