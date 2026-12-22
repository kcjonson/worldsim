#pragma once

// The stance a creature's mood gives its figure (docs/technical/rendering/skeleton-figures.md, section 4.10): the
// figure's <postures> table read against what the sim has, with the mood band held steady at a band's edge so a
// mood hovering there does not flip the stance back and forth.

#include <assets/figure/FigureDef.h>

#include <cstddef>
#include <optional>
#include <string_view>

namespace assets {
	class MoodConfig;
}

namespace ecs {

	struct Posture;

	/// A posture follows a mood band only once mood is this far past the band's edge, either way.
	inline constexpr float kPostureBandMargin = 2.0F;

	/// The band a posture goes by for a creature at `mood` whose posture went by `held` before: `held` while mood is
	/// within kPostureBandMargin of that band, else the band mood is in.
	[[nodiscard]] std::size_t steadyBand(const assets::MoodConfig& config, float mood, std::optional<std::size_t> held);

	/// What a row of the table is matched against.
	struct PostureFacts {
		bool			 asleep = false;
		bool			 episode = false;
		std::string_view band; ///< the mood band's name
	};

	/// The posture of the first row of the figure's table that matches; null when none does, or the row says none.
	[[nodiscard]] const assets::PostureDef* postureFor(const assets::FigureDef& figure, const PostureFacts& facts);

	/// What a creature is and feels this tick.
	struct PostureMoment {
		bool  asleep = false;
		bool  episode = false;
		float mood = 0.0F;
	};

	/// Settles `posture` for a creature drawn as `figure`: a forced posture the figure no longer has is let go, the
	/// band it goes by is held or moved, and its name is the forced posture's when there is one, else the table's.
	void settlePosture(const assets::FigureDef& figure, const assets::MoodConfig& config, const PostureMoment& moment, Posture& posture);

} // namespace ecs
