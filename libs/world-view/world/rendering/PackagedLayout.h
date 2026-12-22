#pragma once

#include "assets/AssetRegistry.h"
#include <glm/vec2.hpp>

#include <cstdint>

// Packaged furniture on the ground and in a colonist's arms is one crate, the parts item PackagingCrate, drawn
// at a turn as any placed item is (rotatable-placed-items.md). Shared by the dynamic render path, the selection
// hit-test and outline, and the carrier's drawing (skeleton-figures.md 4.11) so they place the same crate.
//
// A packaged entity's point is the middle of the south edge of the ground its crate is given, a box kCrateWidth
// by kCrateHeight that drops and other crates keep clear of; the crate stands on that box's middle.

namespace worldview {

	inline constexpr const char* kCrateDefName = "PackagingCrate";
	inline constexpr float		 kCrateWidth = 1.0F;
	inline constexpr float		 kCrateHeight = 0.75F;
	/// A crate on the ground stands square to the view: the sim keeps no turn for it.
	inline constexpr uint32_t kGroundCrateTurnQuanta = 0;

	[[nodiscard]] inline uint32_t packagedCrateTemplate() {
		return assets::AssetRegistry::Get().templateId(kCrateDefName, {});
	}

	/// The middle of the crate's ground, where the crate stands (its parts pivot), and that ground as a circle
	/// (center, radius) for keeping ground drops clear of it.
	[[nodiscard]] inline glm::vec2 packagedFootprintCenter(glm::vec2 posValue) {
		return {posValue.x, posValue.y - kCrateHeight * 0.5F};
	}
	inline constexpr float kPackagedFootprintRadius = 0.625F; // half the crate's diagonal
	static_assert(
		kPackagedFootprintRadius * kPackagedFootprintRadius
		== (kCrateWidth * 0.5F) * (kCrateWidth * 0.5F) + (kCrateHeight * 0.5F) * (kCrateHeight * 0.5F)
	);

} // namespace worldview
