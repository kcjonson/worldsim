#pragma once

namespace ecs {

	/// A creature living wild (ecs/WildAnimals.h): no colony member, and no anchor, so it keeps no ground loaded. Its
	/// herd was placed when its chunk first loaded, and it lives on whatever the chunk does after.
	struct WildAnimal {};

} // namespace ecs
