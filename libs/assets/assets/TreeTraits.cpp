#include "TreeTraits.h"

#include "assets/AssetDefinition.h"
#include "world/generation/GroveShape.h"

#include <array>
#include <cstddef>

namespace assets {

	namespace {

		// Share of a tree's age value that comes from the age field; the rest is its own hash,
		// so a patch leans one way without every tree in it being the same age.
		constexpr float kFieldShare = 0.6F;

		// In a thicket core the age value is scaled by (1 - this), so a thicket is a dense
		// stand of young trees rather than veterans packed trunk to trunk.
		constexpr float kThicketYoungLean = 0.6F;

		// Groves::ageAt at the quantiles i/16 (its distribution is the same at any feature
		// size and seed), measured over 2.56 million samples across 64 seeds; the ends are its
		// range. Mapping through them makes the field uniform, so the age weights hold.
		constexpr std::array<float, 17> kFieldQuantiles{
			0.0F,	   0.25495F, 0.31032F, 0.35091F, 0.38527F, 0.41610F, 0.44502F, 0.47274F, 0.5F,
			0.52728F, 0.55495F, 0.58388F, 0.61491F, 0.64926F, 0.68992F, 0.74540F, 1.0F,
		};

		float uniformFromField(float field) {
			constexpr size_t kSteps = kFieldQuantiles.size() - 1;
			for (size_t i = 0; i < kSteps; ++i) {
				if (field < kFieldQuantiles[i + 1]) {
					const float t = (field - kFieldQuantiles[i]) / (kFieldQuantiles[i + 1] - kFieldQuantiles[i]);
					return (static_cast<float>(i) + t) / static_cast<float>(kSteps);
				}
			}
			return 1.0F;
		}

		// The CDF of a * U1 + b * U2 for independent uniforms U1 and U2, with a = kFieldShare,
		// b = 1 - a, and a >= b: turns the blend of field and hash back into a uniform value.
		float uniformFromBlend(float x) {
			constexpr float a = kFieldShare;
			constexpr float b = 1.0F - kFieldShare;
			if (x <= b) {
				return x * x / (2.0F * a * b);
			}
			if (x <= a) {
				return (2.0F * x - b) / (2.0F * a);
			}
			const float r = 1.0F - x;
			return 1.0F - r * r / (2.0F * a * b);
		}

	} // namespace

	uint8_t ageClassOf(const AssetDefinition& def, const AgeReads& reads) {
		const float field = uniformFromField(reads.field);
		const float thicket = world::grove::thicketWeight(reads.stand);
		const float age = uniformFromBlend(kFieldShare * field + (1.0F - kFieldShare) * reads.own) * (1.0F - kThicketYoungLean * thicket);

		// The weights may sum to a hair under 1, so an age past them all is the last class that has one.
		size_t last = 0;
		float  cumulative = 0.0F;
		for (size_t i = 0; i < def.ageClasses.size(); ++i) {
			if (def.ageClasses[i].weight <= 0.0F) {
				continue;
			}
			last = i;
			cumulative += def.ageClasses[i].weight;
			if (age < cumulative) {
				return static_cast<uint8_t>(i);
			}
		}
		return static_cast<uint8_t>(last);
	}

} // namespace assets
