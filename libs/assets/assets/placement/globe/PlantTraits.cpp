#include "PlantTraits.h"

#include "assets/AssetDefinition.h"
#include "assets/placement/PlacementExecutor.h"

#include <core/IntegerDivision.h>
#include <world/generation/GroveShape.h>

#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace assets::globe {

	namespace {

		constexpr std::int64_t	kCellMillimeters = 100;
		constexpr std::uint64_t kAgeSalt = 0x7EE5A9E5C0FFEEU;
		constexpr std::uint64_t kVariantSalt = 0x5A71A27B10CCU;

		// As in TreeTraits.cpp, which has the reasons: how much of an age is the field's, how much younger a thicket is, and
		// the field's quantiles, which make it uniform.
		constexpr float					kFieldShare = 0.6F;
		constexpr float					kThicketYoungLean = 0.6F;
		constexpr std::array<float, 17> kFieldQuantiles{
			0.0F,
			0.25495F,
			0.31032F,
			0.35091F,
			0.38527F,
			0.41610F,
			0.44502F,
			0.47274F,
			0.5F,
			0.52728F,
			0.55495F,
			0.58388F,
			0.61491F,
			0.64926F,
			0.68992F,
			0.74540F,
			1.0F,
		};

		float uniformFromField(float field) {
			constexpr std::size_t kSteps = kFieldQuantiles.size() - 1;
			for (std::size_t i = 0; i < kSteps; ++i) {
				if (field < kFieldQuantiles[i + 1]) {
					const float share = (field - kFieldQuantiles[i]) / (kFieldQuantiles[i + 1] - kFieldQuantiles[i]);
					return (static_cast<float>(i) + share) / static_cast<float>(kSteps);
				}
			}
			return 1.0F;
		}

		// Makes a sum of two uniform numbers, by their shares, uniform again.
		float uniformFromBlend(float blend) {
			constexpr float kOwnShare = 1.0F - kFieldShare;
			if (blend <= kOwnShare) {
				return blend * blend / (2.0F * kFieldShare * kOwnShare);
			}
			if (blend <= kFieldShare) {
				return (2.0F * blend - kOwnShare) / (2.0F * kFieldShare);
			}
			const float rest = 1.0F - blend;
			return 1.0F - rest * rest / (2.0F * kFieldShare * kOwnShare);
		}

	} // namespace

	TreeTraits plantTraits(const PlantTraitsArgs& args) {
		const AssetDefinition&		  def = args.def;
		const geometry::globe::Place& place = args.place;
		const auto					  cellOf = [](std::int64_t number) {
			   return geometry::floorDiv(number, kCellMillimeters);
		};
		const glm::i64vec3	cell(cellOf(place.x), cellOf(place.y), cellOf(place.z));
		const std::uint64_t defKey = draws::combine(args.worldSeed, draws::nameKey(def.defName));
		const auto			drawn = [&](std::uint64_t salt) {
			 std::uint64_t key = draws::combine(defKey, salt);
			 for (const std::int64_t number : {cell.x, cell.y, cell.z}) {
				 key = draws::combine(key, static_cast<std::uint64_t>(number));
			 }
			 return key;
		};

		TreeTraits traits;
		if (def.ageClasses.size() > 1) {
			const glm::dvec3 direction(directionOf(place));
			const float		 field = uniformFromField(args.groves.ageAt(direction));
			const float		 thicket = world::grove::thicketWeight(args.stand ? *args.stand : args.groves.standAt(direction));
			const float		 blend = kFieldShare * field + (1.0F - kFieldShare) * draws::unit(drawn(kAgeSalt));
			const float		 age = uniformFromBlend(blend) * (1.0F - kThicketYoungLean * thicket);

			const std::size_t last = def.ageClasses.size() - 1;
			std::size_t		  ageClass = 0;
			float			  sum = def.ageClasses[0].weight;
			while (ageClass < last && age >= sum) {
				++ageClass;
				sum += def.ageClasses[ageClass].weight;
			}
			traits.ageClass = static_cast<std::uint8_t>(ageClass);
		}
		const std::uint32_t variants = def.ageClasses.empty() ? def.variantCount : def.ageClasses[traits.ageClass].variants;
		if (variants > 1) {
			traits.variant = static_cast<std::uint16_t>(drawn(kVariantSalt) % variants);
		}
		return traits;
	}

	float crownRadius(const cedar::TessellatedMesh& mesh) {
		if (mesh.vertices.empty()) {
			return 0.0F;
		}
		const auto [least, most] = std::ranges::minmax_element(mesh.vertices, {}, [](const auto& vertex) { return vertex.x; });
		return 0.5F * (most->x - least->x);
	}

	float steppedCrown(float radius) {
		return kCrownStepMeters * std::floor(radius / kCrownStepMeters + 0.5F);
	}

} // namespace assets::globe
