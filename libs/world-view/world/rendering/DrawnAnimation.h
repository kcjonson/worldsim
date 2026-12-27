#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>

namespace worldview {

	/// What drawing keeps of a mover from frame to frame, and the simulation knows nothing of. `clip` is the motion clip
	/// it last played and `phase` the position in its cycle, wrapped to [0,1).
	struct DrawnAnimation {
		std::string clip;
		float		phase = 0.0F;
		/// The turn a figure is drawn at (CreaturePose::turnRadians' meaning), eased toward its heading so a change
		/// of path does not snap; unset until it is first drawn.
		std::optional<float> turnRadians;
		/// How many times it has lain down: with who it is and where it lies, what a cover over it is spread by, so
		/// the cloth lies one way for as long as it stays there and another way the next time.
		uint32_t timesLain = 0;
	};

	/// `current` moved toward `target` the short way round by no more than `maxStepRadians`, wrapped to (-pi, pi].
	[[nodiscard]] inline float easedTurn(float current, float target, float maxStepRadians) {
		constexpr float kPi = std::numbers::pi_v<float>;
		const float		apart = std::remainder(target - current, 2.0F * kPi);
		const float		stepped = std::remainder(current + std::clamp(apart, -maxStepRadians, maxStepRadians), 2.0F * kPi);
		return stepped <= -kPi ? stepped + 2.0F * kPi : stepped;
	}

} // namespace worldview
