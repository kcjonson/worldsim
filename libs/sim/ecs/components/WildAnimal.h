#pragma once

namespace ecs {

	/// A creature living wild (ecs/WildAnimals.h): no colony member, and no anchor, so it keeps no ground loaded.
	/// It lives on whatever its chunk does.
	struct WildAnimal {};

} // namespace ecs
