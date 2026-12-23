#pragma once

// PostureSystem: the stance each creature with a mood holds, from its figure's <postures> table.
// See docs/technical/rendering/skeleton-figures.md, section 4.10.

#include "../EntityID.h"
#include "../ISystem.h"
#include "../components/Thoughts.h"

#include <memory>
#include <optional>
#include <vector>

namespace assets {
	struct FigureDef;
	class MoodConfig;
}

namespace ecs {

	class ThoughtTypes;

	/// Priority 360: after ActionSystem, so a tick's posture goes by that tick's mood, episode, and sleep.
	class PostureSystem : public ISystem {
	  public:
		explicit PostureSystem(const assets::MoodConfig& moodConfig);

		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 360; }
		[[nodiscard]] const char* name() const override { return "Posture"; }

	  private:
		const assets::MoodConfig& config;
		/// A figure's rowFeelings, resolved when it is first seen. It holds the figure, so a reloaded one is another.
		struct Resolved {
			std::shared_ptr<const assets::FigureDef> figure;
			std::vector<std::optional<FeelingId>>	 rowFeelings;
		};
		std::vector<Resolved> resolved;
		[[nodiscard]] const std::vector<std::optional<FeelingId>>&
		rowFeelingsOf(const std::shared_ptr<const assets::FigureDef>& figure, const ThoughtTypes& types);

		std::vector<EntityID>	  moody; ///< this tick's creatures with a mood, kept for its storage
	};

} // namespace ecs
