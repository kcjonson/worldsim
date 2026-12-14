#include "assets/GroundSpeedModifiers.h"

#include "assets/AssetRegistry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace assets {

	world::SurfaceSpeedModifiers groundSpeedModifiers(const AssetRegistry& registry) {
		std::vector<std::string> names = registry.getDefinitionNames();
		std::sort(names.begin(), names.end());

		world::SurfaceSpeedModifiers		  modifiers;
		std::array<bool, world::kSurfaceCount> claimed{};
		modifiers.fill(1.0F);
		for (const std::string& name : names) {
			const AssetDefinition* def = registry.getDefinition(name);
			if (def->role != AssetRole::Ground || !def->ground.surface.has_value()) {
				continue;
			}
			const auto surface = static_cast<std::size_t>(*def->ground.surface);
			if (claimed[surface]) {
				continue;
			}
			claimed[surface] = true;
			const float speedModifier = def->ground.speedModifier;
			if (std::isfinite(speedModifier) && speedModifier > 0.0F) {
				modifiers[surface] = speedModifier;
			}
		}
		return modifiers;
	}

} // namespace assets
