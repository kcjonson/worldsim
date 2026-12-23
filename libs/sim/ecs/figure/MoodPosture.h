#pragma once

// The stance a creature's mood gives its figure (docs/technical/rendering/skeleton-figures.md, section 4.10): the
// figure's <postures> table read against what the sim has.

#include <assets/figure/FigureDef.h>

#include "ecs/components/Thoughts.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {

	struct Posture;
	class ThoughtTypes;

	/// What a creature is and feels this tick, which a row of the table is matched against.
	struct PostureFacts {
		bool			 asleep = false;
		bool			 episode = false;
		std::string_view band; ///< the mood band's name
		/// What it has thought; null for a creature that has thought nothing.
		const Thoughts* thoughts = nullptr;
		/// The feeling each row of the table waits on (rowFeelings); a row past its end has none.
		std::span<const std::optional<FeelingId>> rowFeelings;
		double									  now = 0.0; ///< TimeSystem::simulationSeconds
	};

	/// The feeling each row of the figure's table waits on, resolved once for a figure: unset for a row with none, or one
	/// the thoughts config does not have.
	[[nodiscard]] std::vector<std::optional<FeelingId>> rowFeelings(const assets::FigureDef& figure, const ThoughtTypes& thoughtTypes);

	/// The posture of the first row of the figure's table that matches; null when none does, or the row says none.
	[[nodiscard]] const assets::PostureDef* postureFor(const assets::FigureDef& figure, const PostureFacts& facts);

	/// Whether a thought that felt `feeling` arrived, or a held one was repeated, no more than `withinGameMinutes` ago.
	[[nodiscard]] bool feltLately(const Thoughts& thoughts, FeelingId feeling, float withinGameMinutes, double now);

	/// The rows of the figure's table whose feeling the thoughts config does not have, each a line naming the row.
	[[nodiscard]] std::vector<std::string>
	postureFeelingProblems(std::string_view defName, const assets::FigureDef& figure, const ThoughtTypes& thoughtTypes);

	/// Settles `posture` for a creature drawn as `figure`: a forced posture the figure no longer has is let go, and its
	/// name is the forced posture's when there is one, else the table's.
	void settlePosture(const assets::FigureDef& figure, const PostureFacts& facts, Posture& posture);

} // namespace ecs
