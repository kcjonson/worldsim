#pragma once

#include <optional>
#include <string>

namespace ecs {

	/// The stance a creature's mood gives its figure (docs/technical/rendering/skeleton-figures.md, section 4.10).
	/// PostureSystem is its writer; what draws the figure reads `name`.
	struct Posture {
		/// The posture held, by its name in the figure's clips; empty for none.
		std::string name;
		/// A posture held whatever the mood, by name, until it is unset or the figure has no such posture: the dev API's.
		std::optional<std::string> forced;
	};

} // namespace ecs
