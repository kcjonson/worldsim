#pragma once

// The stance a creature's mood gives its figure (docs/technical/rendering/skeleton-figures.md, section 4.10): the
// figure's <postures> table read against what the sim has, with the mood band held steady at a band's edge so a
// mood hovering there does not flip the stance back and forth.

#include "ecs/EntityID.h"

#include <assets/figure/FigureDef.h>

#include <cstddef>
#include <optional>
#include <string_view>

namespace assets {
	class MoodConfig;
}

namespace ecs {

	class World;
	struct AnimationState;

	/// A posture follows a mood band only once mood is this far past the band's edge, either way.
	inline constexpr float kPostureBandMargin = 2.0F;

	/// The band a posture goes by for a creature at `mood` whose posture went by `held` before: `held` while mood is
	/// within kPostureBandMargin of that band, else the band mood is in.
	[[nodiscard]] std::size_t steadyBand(const assets::MoodConfig& config, float mood, std::optional<std::size_t> held);

	/// What a row of the table is matched against.
	struct PostureFacts {
		bool			 asleep = false;
		bool			 episode = false;
		std::string_view band; ///< the mood band's name; empty for a creature with no mood
	};

	/// The posture of the first row of the figure's table that matches; null when none does, or the row says none.
	[[nodiscard]] const assets::PostureDef* postureFor(const assets::FigureDef& figure, const PostureFacts& facts);

	/// The posture `entity`, a creature drawn as `figure`, holds now, kept in `animation` with the band it goes by:
	/// the one forced on it when there is one, else the table's.
	[[nodiscard]] const assets::PostureDef* heldPosture(const World& world, EntityID entity, const assets::FigureDef& figure, AnimationState& animation);

} // namespace ecs
