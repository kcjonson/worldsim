#pragma once

// One person's body resolved from a figure's rules (docs/technical/rendering/skeleton-figures.md, sections 4.3 and
// 4.4): the lengths the skeleton names, every named width, and each bone's cross-sections in metres.

#include "assets/figure/FigureDef.h"

#include <glm/vec3.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace assets {

	/// A cross-section of a part: where along its bone (0 to 1), its half-width across the figure, its half-depth
	/// front to back, and its centre's shift toward the front.
	struct SectionKey {
		float at = 0.0F;
		float width = 0.0F;
		float depth = 0.0F;
		float forward = 0.0F;
		float lod = 0.0F;
	};

	struct FigureBody {
		BodyParameters parameters;
		float		   girth = 0.0F;
		float		   headScale = 1.0F;
		glm::vec3	   headRadii{0.0F}; ///< across, front to back, up
		float		   reach = 1.0F;	///< the reach rule's share (section 5.3)

		/// By bone (SkeletonDef's numbering): its true length, its sections, and the seam radius at its start.
		std::vector<float>					 boneLengths;
		std::vector<std::vector<SectionKey>> sections;
		std::vector<float>					 seamRadii;

		/// A body length (FigureLoader.h's kBodyLengthNames) or a named width, radius, or depth; 0 for no such name.
		[[nodiscard]] float value(std::string_view name) const;

		std::vector<std::pair<std::string, float>> values; ///< the lengths, then the named values in the order written
	};

	/// The body `parameters` describe under the figure's rules. The length rule is fixed for a figure with two legs.
	[[nodiscard]] FigureBody resolveBody(const FigureDef& figure, const BodyParameters& parameters);

} // namespace assets
