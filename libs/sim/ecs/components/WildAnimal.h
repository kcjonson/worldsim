#pragma once

#include "../AnimalKey.h"

#include <cstdint>
#include <optional>

namespace ecs {

	/// A creature living wild (ecs/WildAnimals.h): no colony member, and no anchor, so it keeps no ground loaded. Its
	/// herd was placed when its chunk first loaded, and it lives on whatever the chunk does after.
	struct WildAnimal {
		/// Which animal it is, the same for as long as it lives; World files it by this as the component is added.
		AnimalKey key;

		/// FarAnimalSystem's: too far from every colonist to be seen, so updated in turns.
		bool isFar = false;
		/// The update his last turn was in.
		std::uint64_t steppedAt = 0;
		/// The seconds he is taken on by in this update, none of them between his turns. None given is the update's own.
		std::optional<float> step;
	};

} // namespace ecs
