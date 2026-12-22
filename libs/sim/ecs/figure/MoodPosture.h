#pragma once

// The stance a creature's mood gives its figure (docs/technical/rendering/skeleton-figures.md, section 4.10): the
// figure's <postures> table read against what the sim has.

#include <assets/figure/FigureDef.h>

#include <string_view>

namespace ecs {

	struct Posture;

	/// What a creature is and feels this tick, which a row of the table is matched against.
	struct PostureFacts {
		bool			 asleep = false;
		bool			 episode = false;
		std::string_view band; ///< the mood band's name
	};

	/// The posture of the first row of the figure's table that matches; null when none does, or the row says none.
	[[nodiscard]] const assets::PostureDef* postureFor(const assets::FigureDef& figure, const PostureFacts& facts);

	/// Settles `posture` for a creature drawn as `figure`: a forced posture the figure no longer has is let go, and its
	/// name is the forced posture's when there is one, else the table's.
	void settlePosture(const assets::FigureDef& figure, const PostureFacts& facts, Posture& posture);

} // namespace ecs
